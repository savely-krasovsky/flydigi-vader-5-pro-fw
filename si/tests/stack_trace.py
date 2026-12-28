"""Measure task and IRQ stack usage and check the incoming mask ROM ABI."""

from struct import unpack, unpack_from

from addresses import at
from kernel import DELAYED, READY, RUNNING, SELECTED, members
from machine import IRQ_STACK, MEMCMP, MEMCPY, MEMSET, STRCMP, STRLEN, require
from memory import BASE, PAGE, POOL, STACK_GUARD, TABLE, VALID
from test_diff_tasks import TASK_NAMES

# These services are the only mask ROM hooks on the measured paths.
# The two serial flash controller calls take the bus mode.
ARGUMENTS = {MEMCPY: 3, MEMCMP: 3, MEMSET: 3, STRCMP: 2, STRLEN: 1,
             0x1127D4: 1, 0x1127D8: 1}
CONTEXT_BYTES = 19 * 4


def reservations(machine):
    """Join every live task to one virtual stack slot by its base address."""
    slots = dict(machine.read(at("stacks", "slots")+8*i, "II") for i in range(15))
    slots.pop(0, None)
    require(machine.read(at("stacks", "used"), "B") == (len(slots),), "Stack reservation count")
    previous, end = machine.read(at("stacks", "begin"), "II")
    for base, size in sorted(slots.items()):
        require(previous <= base < base+size <= end and base % PAGE == size % PAGE == 0,
                "Overlapping or unaligned stack reservation")
        previous = base+size
    for queue in range(READY, DELAYED, 20):
        for task in members(machine, queue):
            base, = machine.read(task+64, "I")
            saved, words, name = machine.read(task, "II12s")
            name = name.split(b"\0", 1)[0]
            require(slots.pop(base, None) == words*4, f"{name} stack reservation")
            yield task, name, base, base+words*4, saved
    require(not slots, "Unclaimed stack reservations")


class StackTrace:
    def __init__(self):
        self.pointers = set()
        self.calls = []
        self.switches = []

    def enter(self, core, args):
        service = core.pc & 0x1FFFFFF
        if 0x110000 <= service < 0x120000:
            require(service in ARGUMENTS, f"Unknown ROM service {service:#x}")
            self.calls.append((service, args[:ARGUMENTS[service]], core.get_reg("sp"),
                               core.get_reg("ssp"), core.get_reg("usp")))

    def switched(self, machine):
        # A page move briefly duplicates a tag. Check only after the
        # scheduler has published the new owner and acknowledges SWI.
        table = machine.load(TABLE, 3072)
        pool = machine.load(POOL, 220)
        tags = unpack("<1536H", table)
        pages = [tag & (VALID-1) for tag in tags if tag & VALID]
        low, high, used, capacity = unpack_from("<4H", pool, 212)
        free = int.from_bytes(pool[:192], "little")
        require(len(set(pages)) == len(pages) == used and free.bit_count()+used == capacity and
                all(low <= page < high and not free & (1 << page) for page in pages),
                "Physical page ownership")

        active, = machine.read(RUNNING, "I")
        require(machine.read(SELECTED, "I") == (active,), "Stack owner before SWI clear")
        begin, end = machine.read(at("stacks", "begin"), "II")
        expected = set()
        saved = {}
        for task, name, base, top, sp in reservations(machine):
            require(base+PAGE+4 <= sp <= top-CONTEXT_BYTES and sp % 4 == 0, f"{name} saved context")
            saved[task] = base, top, sp
            if task == active:
                first = base+PAGE
                require(machine.load(first, 4) == b"\x5a"*4, f"{name} active guard")
            else:
                # Suspended tasks retain the page containing their saved
                # registers and all pages above it, including older calls.
                first = sp & -PAGE
            expected.update(range((first-BASE)//PAGE, (top-BASE)//PAGE))
        mapped = {i for i in range((begin-BASE)//PAGE, (end-BASE)//PAGE) if tags[i] & VALID}
        require(active in saved and expected == mapped, "Mapped stack pages")
        self.switches.append((len(self.calls), active, saved, table, pool))

    def headroom(self, machine, tasks):
        # These sessions keep the same virtual reservations while physical
        # pages move between owners. Classify observed SP by reservation.
        remaining = self.pointers.copy()
        margins = {}
        if tasks:
            for _, name, base, top, _ in reservations(machine):
                seen = {sp for sp in remaining if base < sp <= top}
                require(seen, f"{name} stack never active")
                remaining -= seen
                # The first page is unmapped and the next word is the guard.
                margin = min(seen)-base-PAGE-4
                require(margin >= CONTEXT_BYTES, f"{name} no room for context")
                margins[name] = base, top, margin
            require(len(margins) == tasks, "Unaccounted task stack")
        require(remaining and max(remaining) <= IRQ_STACK and min(remaining) >= STACK_GUARD+16,
                "Interrupt stack bounds")
        return margins, min(remaining)-STACK_GUARD-16


class StackPair:
    """Compare only the current pair, dropping checked calls at each boundary."""

    def __init__(self, factory, rebuilt, *, relocated):
        self.both = factory, rebuilt
        self.names = {}
        self.checked = 0
        self.switch_count = 0
        for name, original, symbol in TASK_NAMES:
            linked = rebuilt.symbols[symbol]
            require(relocated or original == linked, f"{name} moved in the layout link")
            if original != linked:
                size = len(name)+1
                require(factory.load(original, size) == rebuilt.load(linked, size) == name+b"\0",
                        f"Relocated task name {name}")
                self.names[original] = linked
        for machine in self.both:
            require(machine.stack_trace is None, "Stack trace already active")
            machine.stack_trace = StackTrace()

    def check(self):
        left, right = (machine.stack_trace.calls for machine in self.both)
        require(len(left) == len(right), "ROM call count")
        for index, (expected, actual) in enumerate(zip(left, right), self.checked):
            if expected[0] == STRCMP:
                names = [self.names.get(p, p) for p in expected[1]]
                expected = (STRCMP, names, *expected[2:])
            if expected != actual:
                raise AssertionError(f"ROM call {index}: {expected} != {actual}")
        self.checked += len(left)
        left.clear()
        right.clear()

        left, right = (machine.stack_trace.switches for machine in self.both)
        require(len(left) == len(right), "Context switch count")
        for index, (expected, actual) in enumerate(zip(left, right), self.switch_count):
            require(expected == actual, f"Scheduler owner, stack or page map at switch {index}")
        self.switch_count += len(left)
        left.clear()
        right.clear()

    def finish(self, *, tasks):
        self.check()
        require(not tasks or self.switch_count, "No task switches observed")
        require(self.checked, "No ROM calls observed")
        left, right = (m.stack_trace.headroom(m, tasks) for m in self.both)
        require(left == right, f"Stack reserves: {left} != {right}")
        for machine in self.both:
            machine.stack_trace = None
