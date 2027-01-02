"""Measure task and IRQ stack usage and check the incoming mask ROM ABI."""

from struct import unpack, unpack_from

from addresses import at
from kernel import RUNNING, SELECTED, TASK_LISTS, members
from machine import FLASH, MEMCMP, MEMCPY, MEMSET, STRCMP, STRLEN, require
from memory import BASE, PAGE, POOL, STACK_GUARD, TABLE, VALID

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
    for queue in TASK_LISTS:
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

    def enter(self, machine, args):
        core = machine.cpu
        service = core.pc & 0x1FFFFFF
        if 0x110000 <= service < 0x120000:
            require(service in ARGUMENTS, f"Unknown ROM service {service:#x}")
            # Buffers on the stack and constants in flash have addresses of
            # their own in each image, and a compiler can copy a constant to
            # the stack first.
            begin, end = machine.read(at("stacks", "begin"), "II")
            stacks = range(begin, end), range(machine.at(STACK_GUARD), machine.irq_stack_top)
            args = args[:ARGUMENTS[service]]
            if service in (STRCMP, STRLEN):
                args = [machine.text(arg) for arg in args]
            else:
                own = *stacks, range(FLASH, machine.flash_code_end)
                args = ["own" if any(arg in area for area in own) else machine.origin(arg)
                        for arg in args]
                # A copy made on the stack is a choice of the compiler. What is
                # done with it shows in the other calls and in the memory.
                if service in (MEMCPY, MEMSET) and args[0] == "own":
                    return
            self.calls.append((service, args))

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
        tops = {task: top for task, (_, top, _) in saved.items()}
        self.switches.append((len(self.calls), active, tops))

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
        require(remaining and max(remaining) <= machine.irq_stack_top and
                min(remaining) >= machine.at("__irq_stack_bottom"),
                "Interrupt stack bounds")
        return margins


class StackPair:
    """Compare only the current pair, dropping checked calls at each boundary."""

    def __init__(self, factory, rebuilt):
        self.both = factory, rebuilt
        self.checked = 0
        self.switch_count = 0
        for machine in self.both:
            require(machine.stack_trace is None, "Stack trace already active")
            machine.stack_trace = StackTrace()

    def skip(self):
        """Startup copies and clears the same state in other pieces, because it
        is spread over the modules here. The caller compares the result."""
        for machine in self.both:
            trace = machine.stack_trace
            trace.calls.clear()
            trace.switches = [(0, *owner) for _, *owner in trace.switches]

    def check(self):
        left, right = (machine.stack_trace.calls for machine in self.both)
        require(len(left) == len(right), "ROM call count")
        for index, (expected, actual) in enumerate(zip(left, right), self.checked):
            if expected != actual:
                raise AssertionError(f"ROM call {index}: {expected} != {actual}")
        self.checked += len(left)
        left.clear()
        right.clear()

        left, right = (machine.stack_trace.switches for machine in self.both)
        require(len(left) == len(right), "Context switch count")
        for index, (expected, actual) in enumerate(zip(left, right), self.switch_count):
            require(expected == actual, f"Scheduler owner or stacks at switch {index}")
        self.switch_count += len(left)
        left.clear()
        right.clear()

    def finish(self, *, tasks):
        self.check()
        require(not tasks or self.switch_count, "No task switches observed")
        require(self.checked, "No ROM calls observed")
        # Each call checks the reserves of its own image.
        left, right = (m.stack_trace.headroom(m, tasks) for m in self.both)
        require(left.keys() == right.keys(), f"Stacks in use: {left} != {right}")
        for machine in self.both:
            machine.stack_trace = None
