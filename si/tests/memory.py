"""BR23 page table and the memory phase of SI startup."""

from machine import IRQ_STACK, Machine, RETURN, require
from p33 import CONTROL, DATA, P33, WRITE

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
    # Keep the harness stack out of the pool being exercised.
    call_stack = IRQ_STACK
    split_startup = True

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs = {MMU: 0, MMU + 4: 0, MMU + 8: 0}
        self.writes = []
        self.p33 = P33(self.p33_access)
        if self.tracing and self.split_startup:
            self.hook(STACK_INIT, self.ready)

    def p33_access(self, op, address, value):
        if op == WRITE and address == 0xA0 and value & 16:
            raise AssertionError("Unexpected processor reset")

    def ready(self, *_):
        self.cpu.set_reg("rets", RETURN)

    def mmio(self, address, width, write, value):
        if address in (CONTROL, DATA):
            return self.p33.io(address, width, write, value)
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


STACKS = 0x117B0
STACKS_READY = 0x1E2BDFC
SWI_CLEAR = 0x10F1A4


class Stacks(Memory):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        if self.tracing and self.split_startup:
            self.hook(STACKS_READY, self.ready)

    def start_stacks(self):
        self.start_mmu()
        self.call(self.symbols.get("stack_init", STACK_INIT), budget=12000)

    def mmio(self, address, width, write, value):
        # The core delegates accesses spanning two virtual pages to its
        # bus callback. Translate each part through its own live mapping.
        if BASE <= address < BASE + 0x30000 and address % PAGE + width > PAGE:
            if write:
                self.store(address, value.to_bytes(width, "little"))
                return
            return int.from_bytes(self.load(address, width), "little")
        if address == SWI_CLEAR:
            require(width == 4 and write and value == 1, "SWI clear")
            self.writes.append((address, value))
            self.cpu.set_reg("swi_pending", self.cpu.get_reg("swi_pending") & ~value)
            return
        return super().mmio(address, width, write, value)

    def physical(self, address):
        if BASE <= address < BASE + 0x30000:
            index, offset = divmod(address - BASE, PAGE)
            entry, = self.read(TABLE + 2 * index, "H")
            require(entry & VALID, f"Unmapped page at {address:#x}")
            return (entry & (VALID - 1)) * PAGE + offset
        return address

    def spans(self, address, size):
        """Split virtual ROM arguments at page boundaries."""
        if not BASE <= address < BASE + 0x30000:
            yield address, size
            return
        while size:
            length = min(size, PAGE - address % PAGE)
            yield self.physical(address), length
            address += length
            size -= length

    def load(self, address, size):
        return b"".join(self.cpu.peek(a, n) for a, n in self.spans(address, size))

    def store(self, address, data):
        for a, n in self.spans(address, len(data)):
            self.cpu.poke(a, data[:n])
            data = data[n:]
