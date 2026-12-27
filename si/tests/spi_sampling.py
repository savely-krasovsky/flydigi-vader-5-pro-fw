"""Change GPIO levels and shared SPI inputs at the original guest sampling boundaries."""

import argparse
from itertools import product

from board import BOARD, CONTROLLER, packet
from bus import Bus
from machine import reference, require

# The zero-based offsets refer to the complete 32-byte frame.
PAIRING, CONTACT, LINK, LEFT, RIGHT = 4, 9, 10, 12, 13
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
                if isinstance(self.change, int):
                    self.pins[0] &= ~(1 << self.change)
                else:
                    self.write(*self.change)
                self.deadline = None
                self.changed = True
        return super().run(count)

    def sample(self, request, first, power, configured, delay, change):
        self.pins[0] = 0xffff ^ (first << 8)
        self.write(CONTROLLER + 348, "B", power)
        self.write(CONTROLLER + 224, "B", configured)
        self.write(CONTROLLER + 328, "I", 0x80)
        self.write(BOARD + 105, "BB", 3, 7)
        self.write(BOARD + 92, "B", 1)
        self.delay, self.change, self.changed = delay, change, False
        reply = self.transaction(request)
        require(self.changed, "Report callback did not reach the scheduled change")
        require(packet(0x24, reply[4:14]) == reply, "Invalid SPI reply or checksum")
        return reply


def edges(poll, first, powered, configured):
    # With both pins high, drive either one low at the sampling boundary.
    if not first and not powered:
        yield "PA8", 243, 8, CONTACT, 0, 1
        yield "PA9", 248, 9, CONTACT, 0, 2

    # PA8 takes priority and skips the five steps used to sample PA9.
    shift = -5 * first
    if not powered:
        yield "input power", 255 + shift, (CONTROLLER + 348, "B", 1), LINK, 2, 1
    else:
        before, after = (2, 1) if configured else (1, 2)
        yield "USB link", 259 + shift, (CONTROLLER + 224, "B", 1-configured), LINK, before, after
        # The configured path also reads the host flags.
        shift += 4 if configured else 1
    if not powered or configured:
        yield "host status", 259 + shift, (CONTROLLER + 328, "I", 0), LINK, 2, 0
    yield "pairing", 264 + shift, (CONTROLLER + 328, "I", 0x2080), PAIRING, 16, 17

    # A request already cleared the previous pairing state. A pure poll
    # takes one more step to clear it inside the report.
    shift += poll
    yield "right motor", 273 + shift, (BOARD + 106, "B", 9), RIGHT, 7, 9
    yield "left motor", 276 + shift, (BOARD + 105, "B", 15), LEFT, 3, 15
    yield "host kind", 292 + shift, (CONTROLLER + 328, "I", 0), PAIRING, 16, 48


def compare(elf, app):
    buses = SamplingBus(app=app), SamplingBus(elf=elf)
    cases = 0
    for poll, first, state in product((False, True), (False, True), ((0, 0), (1, 0), (1, 1))):
        frame = None if poll else EXCHANGE
        for name, step, change, index, old, new in edges(poll, first, *state):
            for offset in (-1, 0, 1):
                when = step + offset
                factory, built = (bus.sample(frame, first, *state, when, change) for bus in buses)
                where = (f"{'poll' if poll else 'exchange'}, PA8 {'low' if first else 'high'}, "
                         f"power={state[0]} configured={state[1]}, {name} after {when} steps")
                require(factory[index] == (new if offset < 0 else old), f"Factory boundary: {where}")
                require(built == factory, f"SPI reply at {where}: {built.hex()} != {factory.hex()}")
                cases += 1
    return cases


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    count = compare(args.elf, reference(args.reference))
    print(f"SPI sampling: {count} replies agree")
