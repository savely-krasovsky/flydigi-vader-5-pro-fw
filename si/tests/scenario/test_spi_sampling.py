"""Change GPIO levels and shared SPI inputs right before and after the report reads them."""

from itertools import product

from addresses import at
from board import controller, packet
from boundary import last_step
from bus import Bus
from machine import require

# The zero-based offsets refer to the complete 32-byte frame.
PAIRING, CONTACT, LINK, LEFT, RIGHT = 4, 9, 10, 12, 13
# More than the whole report takes.
REPORT_STEPS = 2000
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
        return super().run(count)

    def sample(self, request, first, power, configured, delay, change):
        self.pins[0] = 0xffff ^ (first << 8)
        self.write(controller("input_power"), "B", power)
        self.write(controller("link_state"), "B", configured)
        self.write(controller("flags"), "I", 0x80)
        self.write(at("board", "left"), "BB", 3, 7)
        self.write(at("board", "pairing"), "B", 1)
        self.delay, self.change = delay, change
        reply = self.transaction(request)
        self.deadline = None  # The report ended before the change.
        require(packet(0x24, reply[4:14]) == reply, "Invalid SPI reply or checksum")
        return reply


def edges(poll, first, powered, configured):
    # With both pins high, drive either one low at the sampling boundary.
    if not first and not powered:
        yield "PA8", 8, CONTACT, 0, 1
        yield "PA9", 9, CONTACT, 0, 2
    if not powered:
        yield "input power", (controller("input_power"), "B", 1), LINK, 2, 1
    else:
        before, after = (2, 1) if configured else (1, 2)
        yield "USB link", (controller("link_state"), "B", 1-configured), LINK, before, after
    if not powered or configured:
        yield "host status", (controller("flags"), "I", 0), LINK, 2, 0
    yield "pairing", (controller("flags"), "I", 0x2080), PAIRING, 16, 17
    yield "right motor", (at("board", "right"), "B", 9), RIGHT, 7, 9
    yield "left motor", (at("board", "left"), "B", 15), LEFT, 3, 15
    yield "host kind", (controller("flags"), "I", 0), PAIRING, 16, 48


def test_spi_sampling(elf, app):
    buses = SamplingBus(app=app), SamplingBus(elf=elf)
    for poll, first, state in product((False, True), (False, True), ((0, 0), (1, 0), (1, 1))):
        frame = None if poll else EXCHANGE
        for name, change, index, old, new in edges(poll, first, *state):
            replies = []
            for bus in buses:
                def reply(when):
                    return bus.sample(frame, first, *state, when, change)

                last = last_step(lambda when: reply(when)[index] == new, 1, REPORT_STEPS)
                replies.append([reply(when) for when in range(last - 1, last + 3)])
                where = (f"{'poll' if poll else 'exchange'}, PA8 {'low' if first else 'high'}, "
                         f"power={state[0]} configured={state[1]}, {name} at step {last}")
                require([data[index] for data in replies[-1]] == [new, new, old, old], where)
            require(replies[0] == replies[1], f"SPI replies at {where}")
