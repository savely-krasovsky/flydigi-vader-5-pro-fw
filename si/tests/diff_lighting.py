"""Compare the editable profile, playback state and queued changes."""

import itertools
import random
from collections import Counter

from board import CONTROLLER, INPUT
from machine import Machine, require

PATTERNS = 0x2DB9
ACTIVE = CONTROLLER + 4677
LENGTH = 320
BANKS = 22
SELECT = 0x1E02A42
LOOP = 0x1E02AC0
UPLOAD = 0x1E04824


def compare(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    rng = random.Random(SELECT)
    counts = Counter()
    defaults = factory.cpu.peek(PATTERNS, BANKS * LENGTH)
    require(defaults == rebuilt.cpu.peek(PATTERNS, BANKS * LENGTH), "Initial lighting profiles")

    def run(pc, name, args, current, phase, same=False, source=None):
        state = rng.randbytes(5016)
        upload = source or rng.randbytes(LENGTH + 1)
        for machine, entry in ((factory, pc), (rebuilt, name)):
            machine.cpu.poke(CONTROLLER - 8, state)
            machine.cpu.poke(PATTERNS, defaults[:LENGTH])
            machine.cpu.poke(INPUT, upload)
            machine.write(CONTROLLER + 9, "B", current)
            machine.write(CONTROLLER + 1964, "I", phase)
            if same:
                machine.cpu.poke(ACTIVE, defaults[:LENGTH])
            machine.call(entry, *args)
        for addr, size in ((CONTROLLER - 8, 5016), (PATTERNS, BANKS * LENGTH),
                           (INPUT, len(upload))):
            require(factory.cpu.peek(addr, size) == rebuilt.cpu.peek(addr, size),
                    f"{name}{args} current={current} phase={phase}, region {addr:#x}")
        counts[name] += 1

    for bank, phase, mode in itertools.product((*range(BANKS + 1), 255, 256, 257, 0xFFFFFFFF),
                                               (0, 1, 2), (0, 1, 2)):
        for current in (bank & 255, 0, 17):
            run(SELECT, "animation_select", (bank, mode), current, phase)
        run(LOOP, "animation_loop", (bank,), 0, phase, same=True)
    for length, phase, current, same in itertools.product((0, 30, 319, 320, 321, 65535),
                                                          (0, 1, 2), (0, 1), (False, True)):
        data = defaults[:LENGTH] if same else None
        run(UPLOAD, "animation_upload", (INPUT, length), current, phase, source=data)
    return counts, factory.coverage()
