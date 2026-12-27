"""Locate SPI response differences at individual guest steps, outside the parity suite."""

import argparse
from itertools import product

from board import BOARD, CONTROLLER, packet
from bus import Bus
from machine import reference, require

# The zero-based offsets refer to the complete 32-byte frame.
PAIRING, LINK, LEFT, RIGHT = 4, 10, 12, 13
EXCHANGE = packet(0x24, bytes(range(24)))


class SamplingBus(Bus):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.deadline = None
        self.start()
        self.observe_call(self.report, self.begin_report)

    def begin_report(self, *_):
        self.deadline = self.cpu.steps + self.delay

    def run(self, count):
        if self.deadline is not None:
            remaining = self.deadline - self.cpu.steps
            require(remaining >= 0, "Missed SPI sampling boundary")
            if remaining:
                count = min(count, remaining)
            else:
                self.write(*self.change)
                self.deadline = None
                self.changed = True
        return super().run(count)

    def sample(self, request, first, power, delay, change):
        self.pins[0] = 0xffff ^ (first << 8)
        self.write(CONTROLLER + 348, "B", power)
        self.write(CONTROLLER + 224, "B", 0)
        self.write(CONTROLLER + 328, "I", 0x80)
        self.write(BOARD + 105, "BB", 3, 7)
        self.write(BOARD + 92, "B", 1)
        self.delay, self.change, self.changed = delay, change, False
        reply = self.transaction(request)
        require(self.changed, "Report callback did not reach the scheduled change")
        require(packet(0x24, reply[4:14]) == reply, "Invalid SPI reply or checksum")
        return reply


def edges(poll):
    # A request updates and clears the old pairing state before exchange_report.
    # A pure poll encounters that transition inside the report, one step later.
    yield "input_power", 0, 255, (CONTROLLER + 348, "B", 1), LINK, 2, 1
    yield "link_state", 1, 259, (CONTROLLER + 224, "B", 1), LINK, 1, 2
    yield "host status", 0, 259, (CONTROLLER + 328, "I", 0), LINK, 2, 0
    yield "pairing", 0, 264, (CONTROLLER + 328, "I", 0x2080), PAIRING, 16, 17
    yield "right motor", 0, 273 + poll, (BOARD + 106, "B", 9), RIGHT, 7, 9
    yield "left motor", 0, 276 + poll, (BOARD + 105, "B", 15), LEFT, 3, 15
    yield "host kind", 0, 292 + poll, (CONTROLLER + 328, "I", 0), PAIRING, 16, 48


def compare(elf, app):
    buses = SamplingBus(app=app), SamplingBus(elf=elf)
    differences = 0
    for poll, first in product((False, True), repeat=2):
        for name, power, step, change, index, old, new in edges(poll):
            # PA8 has priority and skips the five steps used to sample PA9.
            step -= 5 * first
            for offset in (-1, 0, 1):
                when = step + offset
                factory, built = (bus.sample(None if poll else EXCHANGE, first, power, when, change)
                                  for bus in buses)
                where = f"{'poll' if poll else 'exchange'}, PA8 {'low' if first else 'high'}, {name}"
                require(factory[index] == (new if offset < 0 else old), f"Factory boundary: {where}")
                if factory != built:
                    changed = [i for i, (a, b) in enumerate(zip(factory, built)) if a != b]
                    require(not offset and changed == [index, 31] and built[index] == new,
                            f"Unexpected response difference: {where} after {when} steps")
                    print(f"{where} after {when} steps: byte {index} "
                          f"factory {factory[index]}, rebuilt {built[index]} (checksum follows)")
                    differences += 1
    return differences


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    count = compare(args.elf, reference(args.reference))
    print(f"SPI replies with different samples: {count}")
    raise SystemExit(int(count != 0))
