"""Pair an emulated ARM output with an SI processor booted from a flat file."""

from pathlib import Path
from struct import pack
from typing import NamedTuple

from board import CONTROLLER, packet
from boot_contract import check_board, prepare_loader
from charging import DETECT, LDO5V, LVCMP
from files import entry
from first_boot import ADDRESS, FORMAT, TRIM
from image_boot import load_flat
from interop import ArmBus, ScheduledCompanion, init_identity
from machine import reference, require
from nor import MAPPED, VM_DATA

from elf import field, sym
from test_command import BUFFER, Firmware, PACKET

IDENTIFY = packet(0x23, b"\x28\x72\x82\x14\x20" + bytes(range(11)))
TIM1 = 0x40012C00
HOME = 1 << 27
MENU = 1 << 24


class Output(NamedTuple):
    mode: int
    slot: int
    output: int
    group: int
    si_mode: int


BLUETOOTH = Output(2, 0, 1, 2, 19)
SWITCH = Output(5, 1, 3, 1, 18)
FLASHPLAY = Output(6, 2, 4, 4, 20)


def images(elf, app):
    """Only the flat files supply instructions. The ELF names breakpoints."""
    path = Path(elf)
    image, symbols, _ = load_flat(path, path.with_suffix(".bin"))
    factory = reference(app)
    require(len(image) == len(factory), "Independent application size")
    return (factory, {}), (image, symbols)


def processor(source):
    image, symbols = source
    si = ScheduledCompanion(app=image)
    si.symbols.update(symbols)
    return si


class MainLink:
    """Run ARM display and output logic with an independent SI clock."""

    def __init__(self, main, source):
        self.source = source
        self.si = processor(source)
        self.arm = Firmware(main)
        self.arm.cpu.mem_map(0x40011000, 4096)  # GPIOC
        self.bus = ArmBus(self.arm.cpu, self.si)
        self.info = init_identity(self.arm)
        self.inputs = PACKET + 128

    def default_global(self):
        """Load Main's defaults, including the option to forward Home."""
        arm = self.arm
        address = arm.call(sym("default_global"), BUFFER)
        size = int.from_bytes(arm.cpu.mem_read(BUFFER, 2), "little")
        record = arm.cpu.mem_read(address, size)
        arm.cpu.mem_write(arm.call(sym("settings")) + field("Settings.global"), bytes(record))

    def start(self, mode, paired, *, cable=None, retained=None):
        arm, si = self.arm, self.si
        arm.call(sym("status_mode"), mode.mode)
        arm.call(sym("status_transport"), 0 if cable else 1)
        arm.call(sym("status_percent"), 77)
        if paired:
            slot = arm.call(sym("settings")) + field("Settings.global.pairing") + mode.slot
            arm.cpu.mem_write(slot, b"\x01")
        waits = []

        def delay(ms):
            waits.append(ms)
            if ms == 300:  # Main has restored board power.
                if retained is None:
                    si.launch_without_profile(None, FORMAT + ADDRESS + TRIM, trim_address=VM_DATA+4)
                    si.checkpoints = None
                    si.peer_bytes()
                else:
                    si.store(MAPPED, retained)
                    prepare_loader(si)
                    si.dispatch(True, None, oscillator_saved=False)
                    si.check_writes(0, (), jedec=True)
                    si.start_host(None, None)
                    check_board(si)
                if cable:
                    cable()

        arm.stub(sym("delay_ms"), delay, 1)
        status = arm.call(sym("device_status"))
        require(arm.call(sym("start_io"), status, limit=10000000) == 1, "Main output transition")
        require(waits == [500, 300] and arm.call(sym("board_output_mode")) == mode.output,
                "Main output and power cycle")
        require(arm.cpu.mem_read(self.info + field("DeviceInfo.main_version"), 2) == b"\x28\x72" and
                arm.cpu.mem_read(self.info + field("DeviceInfo.board_version"), 2) == b"\x05\x36",
                "Main and SI versions")
        action = 1 if paired else 2
        require(si.requests == [IDENTIFY, packet(0x20, bytes((mode.group, action)))],
                "Main output selection")
        self.controls = MainControls(arm, self.inputs)
        return bool(si.p33.regs.get(0xA0, 0) & 16)

    def restart(self, mode, *, cable):
        """Model P33 reset after SELECT. Only the NOR contents survive."""
        old = self.si
        request = entry(121, bytes((0x53, mode.si_mode, 0, 1)))
        require(old.load(VM_DATA+64, 8) == request, "Pairing request in VM")
        self.bus.si = self.si = new = processor(self.source)
        new.requests = old.requests  # External SPI log
        new.store(MAPPED, old.contents())
        if cable:
            for reg in (LDO5V, LVCMP):
                new.p33.regs[reg] = new.p33.regs.get(reg, 0) | DETECT
        prepare_loader(new)
        new.dispatch(True, None, oscillator_saved=False)
        hci = new.start_host(mode.si_mode, 1)
        require(new.load(VM_DATA+72, 8) == entry(121, bytes(4)), "Consume pairing request")
        require(new.load(CONTROLLER+682, 13) == bytes(13), "Volatile serial after reset")
        return hci

    def elapse(self):
        for _ in range(10):
            self.arm.call(sym("timebase_tick"))
        return self.arm.call(sym("ticks"))

    def poll(self):
        self.arm.call(sym("display_poll"), self.inputs, limit=10000000)
        # CompanionInput comes first in the frame, immediately before the output.
        return self.arm.cpu.mem_read(self.inputs, field("Inputs.output"))


class MainControls:
    """Run the default Main mapping and observe the two grip timer channels."""

    def __init__(self, arm, inputs):
        self.arm = arm
        self.inputs = inputs
        arm.call(sym("mapping_init"), limit=500000)
        default = arm.call(sym("default_mapping"), BUFFER)
        size = int.from_bytes(arm.cpu.mem_read(BUFFER, 2), "little")
        arm.call(sym("mapping_enqueue"), 0, default, size, limit=500000)
        self.put("controls.buttons_valid", b"\x01")
        self.put("controls.axes_valid", b"\x01")
        # A test period of 255 makes the two duty values directly visible.
        arm.cpu.mem_map(TIM1 & ~4095, 4096)
        arm.cpu.mem_write(TIM1+0x2C, pack("<H", 255))
        arm.call(sym("grips_init"))
        for side in (0, 1):
            arm.call(sym("grips_enable_rumble"), side, 1)

    def address(self, member):
        return self.inputs + field("Inputs." + member)

    def put(self, member, value):
        self.arm.cpu.mem_write(self.address(member), value)

    def update(self):
        self.arm.call(sym("mapping_update"), 1, self.address("companion"),
                      self.address("feedback"), self.address("controls"), limit=500000)

    def sample(self, mask, triggers, motion):
        self.put("controls.buttons", pack("<I", mask))
        self.put("controls.lt", bytes(triggers))
        self.put("controls.imu_valid", bytes([motion is not None]))
        if motion is not None:
            self.put("raw.gyro", pack("<6h", *motion))
        # Hold the physical controls across three 1 ms mapping steps.
        for _ in range(3):
            self.update()
        self.arm.call(sym("companion_reports_update"), self.inputs, limit=50000)

    def grips(self, levels, expected):
        self.update()
        cpu = self.arm.cpu
        pair = self.address("controls.mapped.left")
        active = cpu.mem_read(self.address("feedback.active"), 1)[0]
        require(cpu.mem_read(pair, 2) == levels and active == any(levels), "Main grip mapping")
        self.arm.call(sym("grips_update"), pair, active, 0, BUFFER, limit=50000)
        require(cpu.mem_read(BUFFER, 4) == bytes([levels[0]]*2 + [levels[1]]*2), "Grip samples")
        # TIM1 CCR1 is inverted. CCR3 drives the complementary output.
        compare = tuple(int.from_bytes(cpu.mem_read(TIM1+offset, 2), "little")
                        for offset in (0x34, 0x3C))
        require(compare == expected, f"Main grip PWM {compare}")
