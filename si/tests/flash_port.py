"""Exercise the RAM-resident NOR driver below the flash controller."""

from flash import CACHE, SFC
from machine import require
from nor import Nor

TAGS = 0xFC000
CLOCK = 0x2938
ACTIVE = 0x6D94
TICKS = 0x10F0F0
HZ = 96000000


class FlashPort(Nor):
    def __init__(self, **kwargs):
        super().__init__(mock_port=False, **kwargs)
        self.cpu.map(TAGS, 2048)
        self.regs.update({CACHE: 0x3720, SFC: 1, TICKS: 0, TICKS + 4: HZ//100})
        self.write(0x119A4, "III", HZ, HZ//2, HZ//4)
        self.hook(0x1127D4, self.suspend)
        self.hook(0x1127D8, self.resume_sfc)

    def suspend(self, mode, *_):
        require(mode == 1 and self.regs[SFC] & 1, "SFC already off")
        require(self.read(ACTIVE, "B") == (1,), "NOR port not active")
        self.regs[SFC] &= ~1
        self.events.append(("suspend",))

    def resume_sfc(self, mode, *_):
        require(mode == 1 and not self.regs[SFC] & 1, "SFC already on")
        self.regs[SFC] |= 1
        self.events.append(("resume",))

    def run(self, count):
        if self.regs.get(SFC, 1) & 1:
            return super().run(count)
        trace = self.cpu.run_raw_trace(count)
        n, rows = trace
        for pc in rows[:n * 20:20]:
            require((pc & 0x1FFFFFF) < 0x30000, f"Flash access with SFC off at {pc:#x}")
        return self.record(trace) if self.tracing else n

    def mmio(self, address, width, write, value):
        if address == TICKS and not write:
            self.regs[TICKS] = (self.regs[TICKS] + 32) % (self.regs[TICKS + 4] + 32)
        return super().mmio(address, width, write, value)

    def seed_cache(self, page):
        # Four consecutive pages in every set. Include non-tag flag bits.
        self.write(TAGS, "512I", *[0xC0000000 | (page + i % 4) for i in range(512)])
