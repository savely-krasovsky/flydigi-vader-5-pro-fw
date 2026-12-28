"""Match controller dispatch order, wakeups and CRC port input."""

import random

from diff_memory import MemoryPair
from machine import require
from storage import Storage

GROUP, WORKERS, NAMES = 0x18040, 0x18100, 0x18200
START, STOP, WAIT, WAKE, RUN = range(0x1DFE000, 0x1DFE014, 4)


class Workers(Storage):
    def __init__(self, **options):
        super().__init__(**options)
        self.error = 0
        self.schedule = {}
        self.write(GROUP, "6I", GROUP, GROUP, START, STOP, WAIT, WAKE)
        self.hook(START, self.start)
        self.hook(STOP, self.stop)
        self.hook(WAIT, lambda task, delay, *_: self.events.append(("wait", task, delay)))
        self.hook(WAKE, self.wake)
        self.hook(RUN, self.run_worker)

    def start(self, entry, task, *_):
        require(entry == self.symbols.get("workers_run", 0x1E0EE76), "Worker dispatch address")
        self.events.append(("start", task))
        return self.error

    def stop(self, task, *_):
        self.events.append(("stop", task))
        return self.error

    def wake(self, *_):
        self.events.append(("wake",))
        return self.error

    def run_worker(self, worker, *_):
        self.events.append(("run", worker))
        self.write(worker+21, "BB", *self.schedule[worker])


class WorkerPair(MemoryPair):
    def check(self, name):
        super().check(name)
        require(self.factory.events == self.rebuilt.events, f"{name} callbacks")


def compare(elf, app):
    pair = WorkerPair(elf, app, ((GROUP, 768),), Workers)
    rng = random.Random(0x1E0EE76)
    names = (b"hci_controller", b"ble", b"x", b"a"*31, b"a"*30+b"b")
    slots = [WORKERS + i*24 for i in range(len(names))]
    for i, name in enumerate(names):
        address = NAMES + 32*i
        for machine in pair.both:
            machine.store(address, name+b"\0")
            machine.write(slots[i]+20, "B", i+4)
        pair.call("worker_name_id", 0x1E0EDE4, address, result=True)
    for machine in pair.both:
        machine.error = 5
    pair.call("worker_register", 0x1E0EE1C, slots[0], NAMES, RUN, GROUP, result=True)
    pair.call("workers_run", 0x1E0EE76, GROUP)
    require(pair.factory.events == [("wait", 0, GROUP & 255)], "Empty worker list")
    for machine in pair.both:
        machine.error = 0
    for i, slot in enumerate(slots):
        pair.call("worker_register", 0x1E0EE1C, slot, NAMES+32*i, RUN, GROUP, result=True)
        pair.call("worker_register", 0x1E0EE1C, WORKERS+160, NAMES+32*i, RUN, GROUP, result=True)
    for _ in range(80):
        for slot in slots:
            if rng.getrandbits(1):
                pair.call("worker_wake", 0x1E0E89E, slot, result=True)
            state = rng.choice(((1, 0), (0, 0), (0, 1), (0, 252), (0, 255)))
            for machine in pair.both:
                machine.schedule[slot] = state
        pair.call("workers_run", 0x1E0EE76, GROUP)
    for machine in pair.both:
        for i, slot in enumerate(slots):
            machine.write(slot+21, "BB", 0, 255-i)
    pair.call("workers_dispatch", 0x1E0EEBC, GROUP)
    require(pair.factory.events == [("wait", 0, 251)], "Shortest unsigned worker delay")
    rng.shuffle(slots)
    for machine in pair.both:
        machine.error = 13
    for slot in slots:
        pair.call("worker_remove", 0x1E0EEE6, slot, result=True)
    counts, coverage = pair.results()

    # A callback may leave itself ready or ask for a delay, never both.
    # Inject the conflicting result and check that the dispatcher halts
    # before the group's wait callback can run.
    from kernel import LOCK_DEPTH

    pair = WorkerPair(elf, app, ((GROUP, 768),), Workers)
    for cpu in pair.both:
        cpu.store(NAMES, b"ble\0")
        cpu.schedule[WORKERS] = (1, 1)
    pair.call("worker_register", 0x1E0EE1C, WORKERS, NAMES, RUN, GROUP, result=True)
    for cpu in pair.both:
        def asserting(*_, machine=cpu):
            machine.terminated = True

        cpu.cpu.set_reg("icfg", 0x300)
        cpu.observe_call(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserting)
    pair.call("workers_run", 0x1E0EE76, GROUP)
    for cpu in pair.both:
        require(cpu.events == [("run", WORKERS)] and cpu.terminated and
                cpu.read(LOCK_DEPTH, "I") == (1,) and cpu.cpu.get_reg("icfg") == 0x100,
                "Ready worker with a delay")
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage
