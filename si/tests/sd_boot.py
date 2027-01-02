"""BR23 loader handoff and an SDFILE directory on the SPI0 NOR model."""

from addresses import at, size
from files import header
from flash_port import PINS, SFC, SPI, SpiFlash
from machine import require
from nor import BASE, CURRENT, MAPPED, PARTITION, STATE, VM_DATA
from storage import Storage

BOOT, PARAMETERS = at("boot_info"), 0x18500
ROUTE, SECONDARY, PORT_B = 0x1E5118, 0x1E511C, 0x1E5048
BTIF, CONFIG = MAPPED+4096, MAPPED+8192


class SdBoot(SpiFlash):
    vm_size = 8192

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
        self.store(MAPPED, header(b"root", 0, PARTITION - BASE + self.vm_size, 3))
        self.store(MAPPED+32, header(b"btif", 4096, 4096))
        self.store(MAPPED+64, header(b"vm", PARTITION, self.vm_size, 16))
        self.store(MAPPED+96, header(b"cfg_tool.bin", 8192, 512, 0, True))
        self.write(VM_DATA, "I", CURRENT)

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
