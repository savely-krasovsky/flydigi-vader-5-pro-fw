"""Compare timer ownership, callbacks, auto-repeat and deferred cancellation."""

from diff_memory import MemoryPair
from machine import require
from timers import HANDLER, HIGH, HIGH_TICKS, SEQUENCE, USER, WINDOWS, Timers, timers


def compare(elf, app):
    pair = MemoryPair(elf, app, WINDOWS, Timers)
    for device in pair.both:
        device.prepare()
    for now in (10, 0x7FFFFFFC, 0xFFFFFFFC):
        for device in pair.both:
            device.write(SEQUENCE, "H", 0xFFFE)
            device.write(HIGH_TICKS, "I", now)
        first = pair.call("timer_high_poll", 0x1E2A702, HANDLER, result=True)
        second = pair.call("timer_high_once", 0x1E2ABE8, 0x55, HANDLER, 7, result=True)
        require((first, second) == (65535, HANDLER & 65535), "Timer ID at wrap")
        for device in pair.both:
            device.write(SEQUENCE, "H", 0xFFFF)
        duplicate = pair.call("timer_high_add", 0x1E2A6D8, 42, HANDLER, 8, 0, result=True)
        require(duplicate == second + 1, "Collision after wrap")
        pair.call("timer_high_add", 0x1E2A6D8, 0, 0, 1, 1, result=True)
        pair.call("timer_user_start", 0x1E2A96A)
        user, = timers(pair.factory, USER)
        user_id, = pair.factory.read(user + 28, "H")
        for step in range(13):
            for device in pair.both:
                device.write(HIGH_TICKS, "I", (now + step) & 0xFFFFFFFF)
            if step == 7:
                pair.call("timer_high_cancel", 0x1E2A716, first)
            if step == 9:
                for timer_id in (0, second, duplicate):
                    pair.call("timer_high_cancel", 0x1E2A716, timer_id)
            if step == 11:
                pair.call("timer_user_cancel", 0x1E2ABEC, user_id)
            pair.call("timer_high_dispatch", 0x1E2A780)
            require(pair.factory.events == pair.rebuilt.events, "Timer callback arguments or mask")
            for head in (HIGH, USER):
                require(list(timers(pair.factory, head)) == list(timers(pair.rebuilt, head)),
                        "Active timers")
            pair.call("timer_high_idle", 0x1E2A99A, result=True)
        require(not list(timers(pair.factory, HIGH)) and not list(timers(pair.factory, USER)),
                "Leaked timers")
    return pair.results()
