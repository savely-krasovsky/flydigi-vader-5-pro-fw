"""High and task timers share a pair of static slots, then use the heap."""

from kernel import LOCK_DEPTH, seed_scheduler
from machine import require
from memory import Stacks

HIGH_TICKS, HIGH, NORMAL, USER = 0x296C, 0x2970, 0x2978, 0x2980
POOL = 0x6E18
SEQUENCE = 0x7310 + 172
HANDLER = 0x1DF0102
WINDOWS = ((HIGH_TICKS, 28), (POOL, 64), (SEQUENCE, 2), (0x4FB8, 12), (0x117A8, 8),
           (0x2F000, 0xF80))


def timers(device, head):
    previous, current = head, device.read(head, "I")[0]
    count = 0
    while current != head:
        count += 1
        nxt, prev = device.read(current, "2I")
        require(count <= 100 and prev == previous, "Invalid timer chain")
        yield current
        previous, current = current, nxt
    require(device.read(head + 4, "I")[0] == previous, "Broken timer tail")


def setup(device):
    device.start_stacks()
    seed_scheduler(device)
    device.hook(HANDLER, lambda arg, *_: device.events.append((arg, device.read(LOCK_DEPTH, "I")[0])))


class Timers(Stacks):
    def prepare(self):
        setup(self)
