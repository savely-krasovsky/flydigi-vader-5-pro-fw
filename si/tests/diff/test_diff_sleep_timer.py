"""Exercise both low-power counters over the P33 SPI port."""

import itertools
import random

from addresses import at, field, size
from kernel import LOCK_DEPTH
from machine import require
from p33 import P33, SET, WRITE
from sleep import CLIENT, IRQ_CLIENTS, IRQ_SYSTEM, POWER, LowPower
from test_diff_memory import MemoryPair
from test_diff_p33 import PowerPair


class TimerPort(P33):
    """Change the wake settings at the end of the address phase."""

    def __init__(self, device):
        super().__init__(device.p33_access)
        self.device = device
        self.control = 0xC0

    def exchange(self):
        super().exchange()
        if self.frame == [WRITE, 0x40]:
            require(self.device.read(LOCK_DEPTH, "I") == (1,), "Unlocked timer burst")
            self.device.write(at("power", "overhead"), "I", 23)
            self.device.store(at("power", "stabilization[4]"), bytes((1, 3, 5)))


def test_sleep_timer(elf, app):
    rng = random.Random(0x1E0DAC2)
    pair = PowerPair(elf, app)
    for device in pair.both:
        device.p33.control = 0xC0
    for state, index in itertools.product(range(8), range(2)):
        for device in pair.both:
            device.p33.regs[0x35] = state
        pair.call("__hw_nv_timer_is_runnig", index, result=True)
    for rate, usec in itertools.product((32000, 32768, 1000000, 2000000, 0xFFFFFFFF),
                                       (0, 1, 31, 999, 1000, 10**6, 0xFFFFFFFE, 0xFFFFFFFF)):
        for device in pair.both:
            device.write(at("power", "frequency"), "I", rate)
        pair.call("__tus_cnt", usec, result=True)
        low = pair.call("__tcnt_us", usec, result=True)
        rounded = (rate * usec + 999999) // 1000000
        require(low == (rounded & 0xFFFFFFFF), "32-bit timer interval")
        # The high word is visible after the PI32v2 add but is outside
        # the return value of the C interface.
        for device in pair.both:
            require(device.cpu.r[1] == rounded >> 32, "High word after rounding")
    for i in range(64):
        rate = rng.choice((32768, 32000, 16000, 32000000))
        usec = rng.choice((0, 1000, 0xFFFFFFFE, rng.getrandbits(32)))
        exponent = rng.randbytes(3)
        delays = bytes(v & 7 for v in exponent)
        count = rng.getrandbits(32)
        for device in pair.both:
            device.p33.counters[2] = count
            device.p33.counters[4] = ~count & 0xFFFFFFFF
            device.p33.latency = i % 3
            device.write(at("power", "overhead"), "3I", 6, 1, 129)
            device.write(at("power", "frequency"), "I", rate)
            device.store(at("power", "stabilization[4]"), delays)
        base = 0x40 if i % 2 else 0x48
        pair.call("sleep_timer_set", base, usec, result=True)
        pair.call("__hw_nv_timer_get_period", base + 4, result=True)
        pair.call("__hw_nv_timer_get_pass_time", 2 if i % 2 else 4, result=True)
        pair.call("sleep_timer_remaining", result=True)
    # The period is decided before selecting the PMU. Read the actual
    # wake overhead and stabilization exponents inside that transaction.
    for device in pair.both:
        device.p33 = TimerPort(device)
        device.write(at("power", "frequency"), "I", 32768)
        device.write(at("power", "overhead"), "I", 5)
        device.store(at("power", "stabilization[4]"), bytes(3))
    pair.call("sleep_timer_set", 0x40, 1000000, result=True)
    for device in pair.both:
        burst = bytes(device.p33.regs[address] for address in range(0x40, 0x48))
        wake = 32768 - 23 - 2 - 8 - 32
        require(burst == wake.to_bytes(4, "big") + (32768).to_bytes(4, "big"),
                "Wake and period words")
    return pair.results()


def test_interrupts(elf, app):

    class ClientTimer(LowPower):
        def p33_access(self, op, address, value):
            super().p33_access(op, address, value)
            if op == SET and address == 0x58:
                self.acks.append(value)

    pair = MemoryPair(elf, app, ((POWER, field("PowerState.before_power_off")), (CLIENT, 4)),
                      ClientTimer)
    for device in pair.both:
        device.acks = []
        device.start_timers()
        device.p33.regs[9] = 0xC5
        device.write(at("power", "client_duration"), "I", 14321)
        device.write(at("power", "overhead"), "I", 20)
        device.write(at("power", "overhead_us"), "I", 600)
        first, ops = 0x18800, 0x18C00
        for i in range(2):
            device.write(first + i * 16 + field("PowerClient.context"), "2I", i, ops)
            device.call(device.symbols["list_link_tail"], first + i * 16, POWER)
        device.write(ops + field("PowerOps.resume"), "2I", 0x1DF2000, 0x1DF2002)
        for i in range(2):
            def callback(arg, usec, *_, index=i, board=device):
                board.events.append((index, arg, usec, board.p33.regs[9]))
            device.hook(0x1DF2000 + 2 * i, callback)
    pair.check("LP timer setup")

    def check(name):
        a, b = pair.both
        require(a.p33.accesses == b.p33.accesses and a.p33.regs == b.p33.regs, f"{name}: P33")
        require(a.events == b.events, f"{name}: callback order")
        for device in pair.both:
            device.p33.accesses.clear()
            device.events.clear()
            device.acks.clear()

    check("setup")
    for line, flags in itertools.product((IRQ_CLIENTS, IRQ_SYSTEM), (0, 32, 128, 160)):
        for device in pair.both:
            device.p33.regs[0x58 + line - IRQ_CLIENTS] = flags
            device.write(at("power", "suspended"), "B", 1)
            device.interrupt(line)
            expected = [(phase, i, 14321, 0xCC) for phase in range(2) for i in range(2)]
            require(device.events == (expected if line == IRQ_CLIENTS and flags & 32 else []),
                    "Timer IRQ phases")
            require(device.p33.regs[9] == 0xC5, "Lost analog settings")
        pair.check("LP timer IRQ")
        check("IRQ")
    for active, count, wake in itertools.product((0, 2), (0, 65535, 0xFFFFFFFE), (0, 32, 128, 160)):
        for device in pair.both:
            device.p33.regs.update({0x35: active, 0x58: wake})
            device.p33.regs.update(enumerate((65536).to_bytes(4, "big"), 0x44))
            device.p33.counters[2] = count
            # The final poll sees both flags. The period ACK ends the
            # loop without repeating the wake callbacks in this case.
            device.status = iter((0, 0xA0))
        pair.call("sleep_timer_rearm", budget=20000)
        for device in pair.both:
            expected = [0x10, 0x40] if wake == 32 else [0x40]
            require(device.acks == (expected if active else []), "Client timer ACK order")
            count_events = 4 if active and wake == 32 else 0
            require(len(device.events) == count_events, "Client wake during timer rearm")
            require(device.p33.regs[9] == 0xC5, "Analog override after polling")
        check("rearm")

    # The first client detaches itself on resume. The second must still
    # wake, and only that client should be visited again for resume_post.
    detach_ops = ops + size("PowerOps")
    for device in pair.both:
        device.write(first + field("PowerClient.context"), "2I", first, detach_ops)
        device.write(detach_ops + field("PowerOps.resume"), "2I",
                     device.symbols["list_detach"], 0x1DF2002)
        device.status = None
        device.p33.regs[0x58] = 32
        device.write(at("power", "client_duration"), "I", 14321)
        device.write(at("power", "suspended"), "B", 1)
        device.interrupt(IRQ_CLIENTS)
        require(device.read(first, "2I") == (first, first), "Client did not detach")
        require(device.events == [(phase, 1, 14321, 0xCC) for phase in range(2)],
                "Resume after client removal")
    pair.check("LP timer detach")
    check("detach")
    return pair.results()
