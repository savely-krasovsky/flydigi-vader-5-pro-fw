"""BR23 boot parameters and the storage initialization sequence in app_core."""

from collections import Counter

from addresses import at, size
from app_stages import ENTRY, PORTS, check_frame, stage
from baseband import oscillator_caps
from board import controller
from events import DISPATCHER
from files import entry
from flash_port import PINS, SFC, SPI, SpiFlash
from machine import RETURN, require
from nor import BASE, MAPPED, PARTITION, STATE, VM_DATA
from p33 import WRITE
from storage import BUFFER, Storage
from test_diff_storage import StoragePair
from test_diff_vfs import IMAGE, MOUNTS, header
from test_diff_vm import VM_WINDOWS
from vm import CURRENT

BOOT, PARAMETERS = at("boot_info"), 0x18500
ROUTE, SECONDARY, PORT_B = 0x1E5118, 0x1E511C, 0x1E5048
BTIF, CONFIG = MAPPED+4096, MAPPED+8192
FLASH_DEVICE, READY = controller("flash_device"), controller("flash_ready")


class BootPort(SpiFlash):
    def __init__(self, **options):
        super().__init__(**options)
        if self.split_startup:
            self.start_stacks()
        self.regs.update({ROUTE: 0, SECONDARY: 3, PORT_B: 0, SPI: 0xc09, PINS+8: 0})
        self.store(STATE, bytes(size("FlashState")))
        self.responses = iter([0xc8, 0x40, 0x13])
        self.install_volume()

    def install_volume(self):
        self.seed_cache(VM_DATA >> 12)
        self.write(PARAMETERS, "IIIHH8s", MAPPED, BASE, MAPPED, 0x1234, 0x3210, bytes(range(8)))
        self.store(MAPPED, header(b"root", 0, 0x6000, 3))
        self.store(MAPPED+32, header(b"btif", 4096, 4096))
        self.store(MAPPED+64, header(b"vm", PARTITION, 8192, 16))
        self.store(MAPPED+96, header(b"cfg_tool.bin", 8192, 512, 0, True))
        self.store(CONFIG+4, entry(121, b"init"))
        self.write(VM_DATA, "I", CURRENT)
        self.store(VM_DATA+4, entry(21, b"model"))

    def apply(self):
        super().apply()
        if self.selected_bytes[:1] == [(1, False, 0x9F)]:
            # End the JEDEC response at CS release. A later erase or
            # program may supply its own sequence of status bytes.
            require(next(self.responses, None) is None, "Incomplete NOR identification")
            self.responses = None

    def mmio(self, address, width, write, value):
        if self.regs.get(SFC, 1) & 1 and address in (SPI, PINS+8):
            return Storage.mmio(self, address, width, write, value)
        return super().mmio(address, width, write, value)


def setup(elf, app, model=BootPort):
    pair = StoragePair(elf, app, (*VM_WINDOWS, (BOOT, size("BootInfo")), (IMAGE, size("SdImage")),
                                  (MOUNTS, 8), (at("addresses"), size("addresses")),
                                  (at("config_regions"), size("ConfigFiles")), (READY, 4),
                                  (FLASH_DEVICE, size("Device")),
                                  (DISPATCHER, size("EventDispatcher")), (MAPPED, 0x4000),
                                  (at("radio_config"), 32)), model)
    pair.call("boot_accept", PARAMETERS)
    require(pair.factory.read(at("boot_info", "map"), "IIIHH8s") ==
            (BASE, MAPPED, 0x6000, 0x1234, 0x3210, bytes(range(8))), "Boot parameter block")
    return pair


def test_flash(elf, app):
    pair = setup(elf, app)
    for route in (0, 32):
        for cpu in pair.both:
            cpu.write(READY, "B", 0)
            cpu.regs.update({ROUTE: route, PINS+8: 0, PORT_B: 0})
        pair.call("flash_open", 0, result=True)
        pair.call("flash_open", BUFFER, result=True)
        require(pair.factory.read(BUFFER, "I") == (FLASH_DEVICE,), "Device handle")
        require(pair.factory.read(controller("flash_device.driver"), "I") == (READY,),
                "Flash readiness latch")
    return pair.results()


def test_boot(elf, app):
    pair = setup(elf, app)
    pair.call("mailbox_init")
    pair.call("sd_start", result=True, budget=100000)
    require(pair.factory.read(at("boot_info", "vm.start"), "III") == (PARTITION, 0, 8192),
            "VM partition")
    require(pair.factory.read(IMAGE, "4I") == (BASE, MAPPED, MAPPED, MAPPED+0x6000),
            "Volume roots")
    pair.call("records_start", result=True, budget=300000)
    pair.call("records_read", 21, BUFFER, 32, result=True, budget=30000)
    require(pair.factory.load(BUFFER, 5) == b"model", "VM record")
    for cpu in pair.both:
        cpu.responses = None
        cpu.store(BUFFER, b"123456")
    pair.call("records_write", 102, BUFFER, 6, result=True, budget=150000)
    require(pair.factory.load(BTIF, 10) == entry(102, b"123456"), "Address programmed through SPI0")
    require(pair.factory.cycles == pair.rebuilt.cycles, "SPI0 cycles")
    return pair.results()


def test_directory(elf, app):
    class Reset(Exception):
        pass

    class MissingVolume(BootPort):
        def p33_access(self, op, address, value):
            if op == WRITE and address == 0xA0 and value & 16:
                raise Reset

    counts = Counter()
    visited = set()
    for index, name in ((1, b"vm"), (4, b"VM"), (8, b"vM"), (31, b"Vm")):
        pair = setup(elf, app)
        length = 0x5000 + 512*index
        for cpu in pair.both:
            cpu.store(IMAGE, bytes([0xa5])*size("SdImage"))
            cpu.store(MAPPED, header(b"root", 0, length, 3))
            cpu.store(MAPPED+32, header(b"file", 8192, 4096)*(index-1))
            cpu.store(MAPPED+32*index, header(name, PARTITION, 8192, 16))
            # A second match must not override the first, even if its case
            # is an exact copy of the lookup string.
            cpu.store(MAPPED+32*(index+1), header(b"vm", PARTITION+4096, 4096, 16))
            cpu.store(MAPPED+32*(index+2), header(b"end", 0, 0, 0, True))
        status = pair.call("sd_start", result=True, budget=100000)
        volume = pair.factory.read(at("boot_info", "vm.start"), "III")
        require(status == 0 and volume == (PARTITION, 0, 8192), "Select the first VM volume")
        require(pair.factory.read(IMAGE, "6I") == (BASE, MAPPED, MAPPED, MAPPED+length, 0, 0),
                "SDFILE resource root")
        counts.update(pair.counts)
        visited.update(pair.factory.coverage())

    # The directory terminator is checked before the name. Even a "vm"
    # record in that slot must request a reset without touching the NOR.
    for name in (b"vm", b"end"):
        pair = setup(elf, app, MissingVolume)
        for cpu in pair.both:
            cpu.store(MAPPED+64, header(name, PARTITION, 8192, 16, True))
            cpu.store(IMAGE, bytes([0xa5])*size("SdImage"))
            cpu.p33.regs[0xA0] = 0x81
            try:
                cpu.call("sd_start", budget=10000)
            except Reset:
                require(cpu.p33.regs[0xA0] == 0x91, "Other P33 power bits changed")
                require(cpu.read(at("boot_info", "vm.start"), "III") == (0, 0, 0),
                        "Terminator used as a volume")
                require(cpu.read(IMAGE, "6I") == (BASE, MAPPED, MAPPED, MAPPED+0x6000, 0, 0),
                        "Partial SDFILE initialization")
                require(not cpu.cycles, "Unexpected flash access without a VM volume")
            else:
                raise AssertionError("Missing VM volume did not request a reset")
        pair.check("missing VM volume")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "SDFILE reset sequence")
        counts.update(pair.counts)
        visited.update(pair.factory.coverage())
    return counts, visited


def test_services(elf, app):
    pair = setup(elf, app)
    pair.call("mailbox_init")
    cpu = pair.factory
    for device in pair.both:
        device.cpu.set_reg("sp", device.call_stack)
        device.cpu.set_reg("rets", RETURN)
        device.cpu.pc = stage(device, ENTRY)
        end = stage(device, PORTS)
        device.cpu.add_breakpoint(end)
        require(device.resume(device.cpu.pc, 500000, (end,)) == end, "Service setup")
        check_frame(device, device.call_stack, "Core service frame")
        require(device.read(oscillator_caps(device), "BB") == (4, 4), "Oscillator defaults")
    pair.check("app_core service tables")
    require(cpu.read(DISPATCHER, "B") == (1,), "Event task started")
    require(cpu.read(at("addresses"), "I") == (BTIF,), "Address volume loaded")
    return pair.results()
