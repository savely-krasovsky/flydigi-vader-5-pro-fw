"""Measure task and IRQ stack usage and check the incoming mask ROM ABI."""

from diff_tasks import TASK_NAMES
from kernel import DELAYED, READY, members
from machine import IRQ_STACK, MEMCMP, MEMCPY, MEMSET, STRCMP, STRLEN, require
from memory import PAGE, STACK_GUARD, STACKS

# These services are the only mask ROM hooks on the measured paths.
# The two serial flash controller calls take the bus mode.
ARGUMENTS = {MEMCPY: 3, MEMCMP: 3, MEMSET: 3, STRCMP: 2, STRLEN: 1,
             0x1127D4: 1, 0x1127D8: 1}


class StackTrace:
    def __init__(self):
        self.pointers = set()
        self.calls = []

    def enter(self, core, args):
        service = core.pc & 0x1FFFFFF
        if 0x110000 <= service < 0x120000:
            require(service in ARGUMENTS, f"Unknown ROM service {service:#x}")
            self.calls.append((service, args[:ARGUMENTS[service]], core.get_reg("sp"),
                               core.get_reg("ssp"), core.get_reg("usp")))

    def headroom(self, machine, tasks):
        # These sessions keep the same virtual reservations while physical
        # pages move between owners. Classify observed SP by reservation.
        remaining = self.pointers.copy()
        margins = {}
        if tasks:
            slots = dict(machine.read(STACKS+80+8*i, "II") for i in range(15))
            slots.pop(0, None)
            require(len(slots) == tasks and machine.read(STACKS+200, "B") == (tasks,),
                    "Stack reservations")
            for queue in range(READY, DELAYED, 20):
                for task in members(machine, queue):
                    base, = machine.read(task+64, "I")
                    words, name = machine.read(task+4, "I12s")
                    name = name.split(b"\0", 1)[0]
                    require(slots.pop(base, None) == words*4, f"{name} stack reservation")
                    seen = {sp for sp in remaining if base < sp <= base+words*4}
                    require(seen, f"{name} stack never active")
                    remaining -= seen
                    # The first page is unmapped and the next word is
                    # the guard. A switch can save another 19 words.
                    margin = min(seen)-base-PAGE-4
                    require(margin >= 19*4, f"{name} no room for context")
                    margins[name] = base, words, margin
            require(not slots and len(margins) == tasks, "Unaccounted task stack")
        require(remaining and max(remaining) <= IRQ_STACK and min(remaining) >= STACK_GUARD+16,
                "Interrupt stack bounds")
        return margins, min(remaining)-STACK_GUARD-16


class StackPair:
    """Compare only the current pair, dropping checked calls at each boundary."""

    def __init__(self, factory, rebuilt, *, relocated):
        self.both = factory, rebuilt
        self.names = {}
        self.checked = 0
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

    def check_calls(self):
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

    def finish(self, *, tasks):
        self.check_calls()
        require(self.checked, "No ROM calls observed")
        left, right = (m.stack_trace.headroom(m, tasks) for m in self.both)
        require(left == right, f"Stack reserves: {left} != {right}")
        for machine in self.both:
            machine.stack_trace = None
