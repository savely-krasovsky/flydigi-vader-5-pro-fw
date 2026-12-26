"""Classic radio arbitration, including connection and scan coexistence."""

from itertools import product

from baseband import LINK
from diff_classic_clock import CLOCK, SLOTS, STATE, ClassicPort, fire, setup
from diff_le import LePair
from machine import require

TIMER, HEAD, CURRENT = 0x2961, 0x2988, 0x6EC0
OPS, START, STOP = LINK + 256, 0x1DF6200, 0x1DF6300
WINDOWS = ((TIMER, 1), (HEAD, 8), (CURRENT, 4), (LINK, 264))


def define(cpu, address, profile, kind, priority=3, quota=2):
    cpu.write(address, "6B3H4I", profile, 3, 7, quota, priority, 8,
              kind, 43, 57, 0, 0, 0, OPS)


def compare(elf, app):
    pair = LePair(elf, app, WINDOWS, ClassicPort)
    # Select both new and already scheduled activities. A second link
    # changes the slot assignment, as does a simultaneous TWS scan.
    groups = ((), (1, 2, 4), (32,), (32, 2, 4), (32, 64), (128,), (128, 4),
              (32, 32), (32, 128), (64,), (2, 32, 1))
    for group, profile, peer in product(groups, range(3), range(3)):
        for kind in (1, 2, 4, 8, 16, 32, 64, 128, 256, 1024, None):
            if kind is None and not group:
                continue
            address = LINK if kind is None else LINK + 160
            for cpu in pair.both:
                entries = [HEAD]
                for i, role in enumerate(group):
                    item = LINK + 32*i
                    define(cpu, item, peer, role)
                    entries.append(item + 16)
                for i, entry in enumerate(entries):
                    cpu.write(entry, "II", entries[(i+1) % len(entries)], entries[i-1])
                if kind is not None:
                    define(cpu, address, profile, kind)
                else:
                    cpu.write(address, "B", profile)
                    cpu.write(address+10, "H", 0 if not peer else 57)
            try:
                pair.call("activity_adjust", 0x1E04AA8, address)
            except AssertionError as error:
                raise AssertionError((group, profile, peer, kind)) from error
    return pair.results()


def bind(cpu):
    def start(item, *_):
        cpu.events.append(("start", item))

    def stop(item, *_):
        cpu.events.append(("stop", item))
        return cpu.stop_delay

    cpu.stop_delay = 0
    cpu.write(OPS, "II", START, STOP)
    cpu.hook(START, start)
    cpu.hook(STOP, stop)


def compare_schedule(elf, app):
    pair = setup(elf, app)
    pair.windows += WINDOWS
    items = [LINK + 32*i for i in range(4)]
    for cpu in pair.both:
        bind(cpu)
        for item, kind, priority in zip(items, (4, 2, 32, 32), (2, 2, 4, 3)):
            define(cpu, item, 1, kind, priority)
        cpu.write(STATE+96, "B", 3)

    def call(name, address, *args):
        pair.call(name, address, *args)
        require(pair.factory.events == pair.rebuilt.events, name)

    for item in items:
        for _ in range(2):
            call("activity_add", 0x1E04E50, item)
    require(pair.factory.read(TIMER, "B") == (2,), "Free slot timer")
    for tick in range(24):
        fire(pair, 100*tick, 4)
    for cpu in pair.both:
        cpu.regs[CLOCK] = 3000
        cpu.stop_delay = 7
    chosen = pair.factory.read(CURRENT, "I")[0]
    other = next(item for item in items if item != chosen)
    call("activity_run", 0x1E0EBA2, other)
    require(pair.factory.regs[SLOTS+12] == 3007, "Busy radio defers the switch")
    for cpu in pair.both:
        cpu.stop_delay = 0
    call("activity_run", 0x1E0EBA2, other)
    call("activity_run_for", 0x1E0EBB6, other, 83)
    require(pair.factory.regs[SLOTS+12] == 3083, "Forced window")
    for item in items:
        call("activity_enable", 0x1E0EB86, item, 0)
    fire(pair, 4000, 4)
    require(pair.factory.regs[SLOTS+12] == 4008, "All activities paused")
    for item in items:
        call("activity_enable", 0x1E0EB86, item, 1)
    fire(pair, 4010, 4)
    call("activity_restart", 0x1E0EB44)
    fire(pair, 4020, 4)
    for item in reversed(items):
        call("activity_remove", 0x1E0EC00, item)
    require(pair.factory.read(TIMER, "B") == (255,), "Released slot timer")
    require(pair.factory.read(STATE+96, "B") == (3,), "Timer ownership")
    return pair.results()
