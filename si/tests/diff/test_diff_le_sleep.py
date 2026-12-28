"""Use the power manager to suspend and resume a live LE slot."""

from addresses import at, field
from machine import require
from p33 import WRITE
from test_diff_le import (PHASE, POWER, SLOTS, WAKE, LePort, expect_le_assert, le_radio,
                          slot_pair)


def test_le_sleep(elf, app):
    pair = slot_pair(elf, app)
    slot = pair.call("le_slot_open", result=True, budget=20000)
    pair.call("le_register_power", slot)
    client, = pair.factory.read(POWER, "I")
    require(pair.factory.read(client + field("PowerClient.context"), "II") ==
            (SLOTS, at("le_power_ops")), "Registered BLE operations")

    def prepare(clock, period, latency, event, instant, state=0):
        for cpu in pair.both:
            cpu.regs.update({28: 0, 20: 0, 52: 0, 44: 0, PHASE: 0, WAKE: 0x80})
            cpu.write(le_radio("latency"), "BBH", bool(latency), state, latency)
            cpu.write(le_radio("instant_valid"), "B", instant is not None)
            cpu.anchors.update({
                (0, 0): clock & 65535, (0, 14): 0x8000 | (clock >> 16),
                (0, 1): 0x8000 | (period & 32767), (0, 15): period >> 16,
                (0, 2): 0x7800 | latency, (0, 3): event, (0, 5): instant or 0,
                (0, 6): 0x0F23, (0, 9): 5 | (latency << 7),
            })

    def timeout():
        return pair.call("power_timeout", POWER, result=True)

    for status, pending, alternate in ((2, 0, 0), (0, 1, 0), (0, 0, 1)):
        prepare(10, 12, 0, 8, None)
        for cpu in pair.both:
            cpu.regs.update({28: status, 12: 1, 20: pending, 48: 1, 52: alternate})
        require(timeout() == 0, "Pending event must inhibit sleep")

    # Software still allows nine skips while the controller has already
    # reduced the anchor latency to zero. Only the current event is available.
    prepare(30, 12, 9, 8, None)
    for cpu in pair.both:
        cpu.anchors[0, 9] = 5
    require(timeout() == 26*625, "Hardware latency disables skipping")

    # The first clock read sees zero. A new countdown begins between
    # the two reads, so the sleep budget must be recomputed.
    prepare(30, 12, 0, 8, None)
    for cpu in pair.both:
        cpu.reads[8] = [0, 0x8000]
    require(timeout() == 26*625, "Countdown rollover")

    # The instant comparison uses a widened event count. The distance
    # used to limit latency wraps at 16 bits instead.
    for event, instant, slots in ((10, 10, 0), (10, 11, 6), (10, 12, 18),
                                  (10, 19, 102), (10, 20, 114),
                                  (0xFFFF, 0, 6), (0, 0, 114), (0, 1, 6)):
        prepare(10, 12, 9, event, instant)
        require(timeout() == slots*625, "Reserve two events before a connection update")

    for clock in (0, 1, 4, 5, 13, 65537):
        for latency, state in ((0, 0), (9, 0), (9, 1), (511, 2)):
            for instant in (None, 0xFFFF, 0, 1, 8, 9, 10, 500):
                prepare(clock, 24, latency, 0xFFFF, instant, state)
                duration = timeout()
                if clock < 5 or instant == 0xFFFF:
                    require(not duration, "Imminent event")
                elif not latency or state == 1:
                    require(duration == (clock-4)*625, "No skipped events")
                if duration:
                    for cpu in pair.both:
                        cpu.regs[28] = 0x1904
                        cpu.reads[PHASE] = [0x800, 0x800, 0]
                        cpu.reads[28] = [0x1904, 0x1900, 0x1920, 0x1921, 0x1921, 0x1921, 0x1929]
                    pair.call("power_suspend", POWER, duration)
                    for cpu in pair.both:
                        require(not any(cpu.reads.values()), "Handshake incomplete")
                        cpu.regs[28] |= 0x80
                    pair.call("power_resume_clients", duration)
                    require(pair.factory.regs[WAKE] == 0x82, "Wake request")

    # The bit count and elapsed remainder share a 625 us slot. Check the
    # precise carry and the corresponding channel wrap and event write.
    for elapsed, bits, skipped in ((624, 0, 1), (624, 1, 0), (625, 0, 0),
                                   (4375, 0, 1), (8125, 0, 2)):
        prepare(6, 6, 9, 0xFFFF, None)
        for cpu in pair.both:
            cpu.regs[44] = bits
        pair.call("power_resume_clients", elapsed)
        anchor = pair.factory.anchors
        require(anchor[0, 3] == 0xFFFF + skipped, "Resumed event count")
        require(anchor[0, 6] == 0x0F00 | ((35 + 15*skipped) % 37), "Resume channel hop")
        require(anchor[0, 2] == 0x7809 and anchor[0, 9] == 0x4C5, "Reload configured latency")

    for period in (6, 22, 0x10002):
        for clock in (1, 5, 6, 20, 0x10003):
            for latency in (0, 1, 37, 511):
                for usec in (0, 624, 625, 1249, 3750, 12500, 475001, 0xFFFFFFFD):
                    prepare(clock, period, latency, 65535, None)
                    for cpu in pair.both:
                        cpu.regs[44] = (625 - usec % 625) % 625
                    pair.call("power_resume_clients", usec)
                    require(pair.factory.regs[32] == usec % 625, "Fractional correction")
                    offset = pair.factory.regs[36]
                    high = (offset >> 16) | (0xFFFF0000 if offset & 0x80000000 else 0)
                    require(pair.factory.regs[40] == high, "Signed high clock")
    pair.call("le_slot_close", slot, budget=20000)
    require(pair.factory.read(POWER, "II") == (POWER, POWER), "BLE power release")
    counts, coverage = pair.results()

    # The power manager can encounter a stale clock between a successful
    # timeout query and suspension. Use a fresh device for each terminal path.
    for stage in ("prepare", "suspend", "resume"):
        pair = slot_pair(elf, app)
        slot = pair.call("le_slot_open", result=True, budget=20000)
        pair.call("le_register_power", slot)
        prepare(30, 12, 0, 8, None)
        duration = timeout()
        require(duration == 26*625, "Initial sleep budget")
        if stage == "resume":
            for cpu in pair.both:
                cpu.regs[28] = 8
            pair.call("power_suspend", POWER, duration)
            for cpu in pair.both:
                cpu.regs[28] = 0
                cpu.anchors[0, 0] = 0
            expect_le_assert(pair, "power_resume_clients", duration)
            require(pair.factory.regs[28] == 0, "No restored clock after a zero countdown")
        else:
            for cpu in pair.both:
                cpu.regs[28] = 0x104 if stage == "prepare" else 8
                cpu.anchors[0, 0] = 27
            expect_le_assert(pair, "power_suspend", POWER, duration)
            expected = 0x121 if stage == "prepare" else 0x29
            require(pair.factory.regs[28] == expected, "Stop with the sleep request pending")
        require(pair.factory.anchors[0, 3] == 8, "Fault does not advance the event counter")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)

    # The radio power client cannot be published after allocation
    # failure. Keep power on past the P33 request to observe the LE guard.
    class DelayedReset(LePort):
        def p33_access(self, op, address, value):
            if op == WRITE and address == 0xA0 and value & 16:
                self.events.append("reset")
            else:
                super().p33_access(op, address, value)

    pair = slot_pair(elf, app, DelayedReset)
    slot = pair.call("le_slot_open", result=True, budget=20000)
    for cpu in pair.both:
        def deny(size, *_, machine=cpu):
            machine.events.append(size)
            return 0

        cpu.hook("malloc", deny)
    expect_le_assert(pair, "le_register_power", slot)
    for cpu in pair.both:
        require(cpu.events == [16, "reset"] and
                cpu.read(slot + field("LeSlot.power_control"), "I") == (0,) and
                cpu.read(POWER, "II") == (cpu.at(POWER), cpu.at(POWER)),
                "Failed LE power registration")
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage
