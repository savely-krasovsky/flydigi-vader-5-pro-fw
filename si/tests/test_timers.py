"""Schedule and cancel high-resolution timers in the standalone firmware."""

from addresses import at, field
from context import JIFFIES, RATE, Contexts
from timers import (COUNTERS, HANDLER, HIGH, HIGH_TICKS, LINE, MESSAGE, NAME, NORMAL, POOL,
                    PRESCALER, SEQUENCE, TIMER1, USER, TaskTimers, Timers, start_timer_clock,
                    timers)


def test_timer_lists_and_sleep_vote(elf):
    si = Timers(elf=elf)
    assert si.symbols["static_hi_timer_begin"] == si.symbols["static_hi_timer_end"]
    assert si.symbols["static_hi_timer_end"] == si.symbols["applications"]
    for head in (HIGH, NORMAL, USER):
        assert si.read(head, "2I") == (head, head)
    si.prepare()
    si.call("timer_user_start")
    user, = timers(si, USER)
    assert si.call("timer_high_idle") == 1
    poll = si.call("timer_high_poll", HANDLER)
    assert si.call("timer_high_idle") == 0
    si.call("timer_high_cancel", poll)
    si.call("timer_high_dispatch")
    assert si.call("timer_high_idle") == 1
    assert list(timers(si, USER)) == [user]
    si.call("timer_user_cancel", si.read(user + field("Timer.id"), "H")[0])
    si.call("timer_high_dispatch")
    assert list(timers(si, USER)) == []


def test_lifetime(elf):
    si = Timers(elf=elf)
    si.prepare()
    first = si.call("timer_high_poll", HANDLER)
    si.call("timer_high_once", 7, HANDLER, 5)
    si.call("timer_high_once", 8, HANDLER, 4)
    a, b, c = timers(si, HIGH)
    assert (a, b) == (POOL, at("timer_pool", "[1]"))
    assert c >= 0x200000
    assert si.call("timer_high_idle") == 0
    si.write(HIGH_TICKS, "I", 11)
    si.call("timer_high_dispatch")
    assert si.events == [(0, 0)]
    si.write(HIGH_TICKS, "I", 12)
    si.call("timer_high_dispatch")
    assert si.events == [(0, 0), (7, 0), (8, 0)]
    assert list(timers(si, HIGH)) == [a]
    si.call("timer_high_cancel", first)
    assert si.call("timer_high_idle") == 0
    si.call("timer_high_dispatch")
    assert si.call("timer_high_idle") == 1


def test_collision(elf):
    si = Timers(elf=elf)
    si.prepare()
    for i in range(3):
        si.write(SEQUENCE, "H", 65535)
        assert si.call("timer_high_poll", HANDLER) == (HANDLER & 65535) + i


def test_post_to_owner(elf):
    si = TaskTimers(elf=elf)
    si.prepare()
    assert si.process() == 0
    timer = si.call("timer_add", 1, HANDLER, 100)
    si.call("timer_modify", timer, 29)
    si.call("timer_set_argument", timer, 2)
    si.call("timer_once", 3, HANDLER, 5)
    assert si.process() == 2
    si.write(JIFFIES, "I", 12)
    assert si.process() == 2
    assert si.call("os_taskq_post_type", NAME, 0x400002, 0, 0) == 0
    assert si.call("task_wait", MESSAGE) == 13
    assert si.events == [3, 2]
    si.call("timer_cancel", timer)
    assert si.process() == 0


def test_timer1_divisor_limits(elf, subtests):
    si = Contexts(elf=elf)
    start_timer_clock(si, 65534000)
    assert si.read(PRESCALER, "2I") == (2, 8191)
    for rate, index, period in ((128000, 16, 0), (129000, 0, 258),
                                (65533999, 1, 32766), (65534000, 2, 8191),
                                (65536000, 2, 8192), (262136000, 3, 8191)):
        with subtests.test(rate=rate):
            si.call("timer_clock_stop")
            assert si.regs[TIMER1] == 0
            si.write(RATE + 8, "I", rate)
            si.call("timer_clock_restart")
            assert si.read(PRESCALER, "2I") == (index, period)
            assert si.regs[TIMER1] == (index << 4) | 9
            assert si.regs[TIMER1 + 8] == period


def test_timer1(elf):
    si = Contexts(elf=elf)
    start_timer_clock(si, 24000000)
    assert si.read(PRESCALER, "2I") == (1, 12000)
    assert si.regs[TIMER1] == 0x19
    assert si.regs[TIMER1 + 8] == 12000
    si.call("timer_high_once", 34, HANDLER, 25)
    si.write(COUNTERS, "I", 77)
    for _ in range(500):
        si.interrupt(LINE)
    assert si.read(COUNTERS, "3I") == (0, 100, 0)
    assert si.read(HIGH_TICKS, "I") == (510,)
    assert si.events == [34]
