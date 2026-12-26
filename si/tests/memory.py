"""BR23 page table and the memory phase of SI startup."""

from machine import Machine, RETURN, require

MMU = 0x100300
TABLE = 0x2C000
BASE = 0x200000
PAGE = 128
VALID = 0x2000
WINDOW = 0x1187C
POOL = 0x11888
START = 0x1E2BC9C
STACK_INIT = 0x1E2BDAE
POOL_WINDOWS = ((WINDOW, 232), (TABLE, 3072))


class Memory(Machine):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs = {MMU: 0, MMU + 4: 0, MMU + 8: 0}
        self.writes = []
        self.hook(0x198, self.reset)
        if self.tracing:
            self.hook(STACK_INIT, self.ready)

    def reset(self, *_):
        raise AssertionError("Unexpected processor reset")

    def ready(self, *_):
        self.cpu.set_reg("rets", RETURN)

    def mmio(self, address, width, write, value):
        if address not in self.regs:
            return super().mmio(address, width, write, value)
        require(width == 4, "Narrow MMU access")
        if write:
            self.writes.append((address, value))
            self.regs[address] = value
        return self.regs[address]

    def start_mmu(self):
        if self.tracing:
            # The original inlines setup just after the once-only guard.
            self.call(START, 0x4FB4, 1, budget=50000)
        else:
            self.call("mmu_init", budget=50000)
        require(self.regs[MMU] & 17 == 1, "Page table left writable or MMU off")
        require(self.regs[MMU + 4] == TABLE and self.regs[MMU + 8] == TABLE + 3071,
                "Unexpected page table")
        self.cpu.mmu(BASE, 0x30000, TABLE, 7, VALID, VALID - 1)
