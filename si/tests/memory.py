"""BR23 page table and the memory phase of SI startup."""

from addresses import at, size
from machine import Machine, require
from p33 import CONTROL, DATA, P33, WRITE

MMU = 0x100300
TABLE = 0x2C000
BASE = 0x200000
PAGE = 128
VALID = 0x2000
POOL = at("page_pool")
STACK_GUARD = at("__irq_stack_guard")
MMU_WINDOWS = ((at("mmu_enabled"), 1), (at("page_table"), 4), (at("page_limit"), 4),
               (POOL, size("PagePool")))
POOL_WINDOWS = (*MMU_WINDOWS, (TABLE, 3072))


class Memory(Machine):
    split_startup = True

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        # Keep the harness stack out of the pool being exercised.
        self.call_stack = self.irq_stack_top
        self.regs = {MMU: 0, MMU + 4: 0, MMU + 8: 0}
        self.writes = []
        self.p33 = P33(self.p33_access)
        self.starting_memory = False

    def p33_access(self, op, address, value):
        if op == WRITE and address == 0xA0 and value & 16:
            raise AssertionError("Unexpected processor reset")

    def fill(self, dst, value, size, unused):
        # The first guard fill is the boundary between the MMU and stack
        # setup and the board startup, which touches the power controller.
        if self.starting_memory and (dst, value, size) == (self.at(STACK_GUARD), 0x5A, 16):
            self.abandon()
            return dst
        return super().fill(dst, value, size, unused)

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
        self.starting_memory = True
        try:
            self.call("kernel_start", budget=50000)
        finally:
            self.starting_memory = False
        require(self.regs[MMU] & 17 == 1, "Page table left writable or MMU off")
        require(self.regs[MMU + 4] == TABLE and self.regs[MMU + 8] == TABLE + 3071,
                "Unexpected page table")
        self.cpu.mmu(BASE, 0x30000, TABLE, 7, VALID, VALID - 1)


STACKS = at("stacks")
SWI_CLEAR = 0x10F1A4


class Stacks(Memory):
    def start_stacks(self):
        self.start_mmu()
        require(self.read(at("stacks", "begin"), "3I") == (BASE, BASE + 480 * PAGE, 480 * PAGE),
                "Stack arena not initialized")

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
            if self.stack_trace is not None:
                self.stack_trace.switched(self)
            self.writes.append((address, value))
            self.cpu.set_reg("swi_pending", self.cpu.get_reg("swi_pending") & ~value)
            return
        return super().mmio(address, width, write, value)

    def physical(self, address):
        address = self.at(address)
        if BASE <= address < BASE + 0x30000:
            index, offset = divmod(address - BASE, PAGE)
            entry, = self.read(TABLE + 2 * index, "H")
            require(entry & VALID, f"Unmapped page at {address:#x}")
            return (entry & (VALID - 1)) * PAGE + offset
        return address

    def spans(self, address, size):
        """Split virtual ROM arguments at page boundaries too."""
        for start, length in super().spans(address, size):
            if not BASE <= start < BASE + 0x30000:
                yield start, length
                continue
            while length:
                taken = min(length, PAGE - start % PAGE)
                yield self.physical(start), taken
                start += taken
                length -= taken
