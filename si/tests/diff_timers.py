"""Compare timer ownership, callbacks, auto-repeat and deferred cancellation."""

from diff_memory import MemoryPair
from machine import require
from timers import (HANDLER, HIGH, HIGH_TICKS, NORMAL, SEQUENCE, USER, WINDOWS, Timers,
                    bind_timers, timers)


class TimerPair(MemoryPair):
    def check(self, name):
        bind_timers(self, callbacks={}, owners={0x1E1488F: "core_name", 0x1E163EA: "event_name"})
        super().check(name)


def compare(elf, app):
    pair = TimerPair(elf, app, WINDOWS, Timers)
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

    # Each collision restarts the search from the head. The final timer
    # encounters three occupied IDs in reverse list order, including zero.
    for sequence, expected in ((0xFFFF, 0), (0xFFFE, 0xFFFF), (0xFFFD, 0xFFFE), (0xFFFD, 1)):
        for device in pair.both:
            device.write(SEQUENCE, "H", sequence)
        assigned = pair.call("timer_high_add", 0x1E2A6D8, 0, 0, 2, 0, result=True)
        require(assigned == expected, "Repeated timer ID collision across zero")
    check_exhaustion(pair)
    return pair.results()


def check_exhaustion(pair):
    from kernel import LOCK_DEPTH

    # Both static slots are occupied. A failed fallback allocation must
    # leave the timer sequence and all three lists alone.
    def reject(device):
        def fail(size, *_):
            device.events.append((size, device.read(LOCK_DEPTH, "I")[0]))
            return 0

        device.hook(device.symbols.get("malloc", 0x1E2E53E), fail)
        device.events.clear()

    for device in pair.both:
        reject(device)
    previous = [[cpu.load(base, size) for base, size in WINDOWS] for cpu in pair.both]
    for name, entry, args in (
            ("timer_high_add", 0x1E2A6D8, (1, HANDLER, 17, 1)),
            ("timer_once", 0x1E2A626, (2, HANDLER, 3)),
            ("timer_add", 0x1E2ABB6, (3, HANDLER, 23)),
            ("timer_user_start", 0x1E2A96A, ())):
        value = pair.call(name, entry, *args, result=bool(args))
        require(not args or value == 0, f"{name} returned a timer after allocation failure")
        for device, snapshot in zip(pair.both, previous, strict=True):
            require(device.events == [(32, 0)], f"{name} allocation under the timer lock")
            require([device.load(base, size) for base, size in WINDOWS] == snapshot,
                    f"{name} changed state on allocation failure")
            device.events.clear()


def compare_tasks(elf, app):
    from context import JIFFIES
    from kernel import LOCK_DEPTH, RUNNING
    from timers import MESSAGE, NAME, POOL, READY, TaskTimers

    pair = TimerPair(elf, app, (*WINDOWS, (JIFFIES, 4), (READY, 80), (0x11694, 280),
                                (0x2CC00, 0x2400)), TaskTimers)
    for device in pair.both:
        device.prepare()
    pair.check("timer task owner")

    def dispatch(now):
        for device in pair.both:
            device.write(JIFFIES, "I", now)
        a, b = (device.process() for device in pair.both)
        require(a == b, f"Timer wait at {now}: {a} != {b}")
        pair.check("timer task scan")
        return a

    def drain():
        pair.call("task_post", 0x259E, NAME, 0x400002, 0, 0, result=True)
        pair.call("task_wait", 0x2646, MESSAGE, result=True, budget=80000)
        require(pair.factory.events == pair.rebuilt.events, "Timer delivery")
        return pair.factory.events

    require(dispatch(10) == 0, "Empty timer list")
    repeat = pair.call("timer_add", 0x1E2ABB6, 4, HANDLER, 33, result=True)
    for delay in (0, 1, 2, 3, 10, 20):
        pair.call("timer_once", 0x1E2A626, delay, HANDLER, delay, result=True)
    pair.call("timer_set_argument", 0x1E2ABBE, repeat, 42)
    for now in range(10, 15):
        dispatch(now)
        delivered = drain()
        if now == 13:
            require(delivered == [42], "Periodic timer argument")
    # Modify computes the deadline from all 32 bits. Restart can only
    # recover the 24 bits stored in the timer record.
    periodic, = timers(pair.factory, NORMAL)
    for delay in (41, 0x1000022, 4, 21, 0xFFFFFFFF):
        now, = pair.factory.read(JIFFIES, "I")
        pair.call("timer_modify", 0x1E2AAD0, repeat, delay)
        require(pair.factory.read(periodic + 20, "I") == ((now + delay // 10) & 0xFFFFFFFF,),
                "Full interval on modify")
        pair.call("timer_restart", 0x1E2AB18, repeat)
        ticks = (delay & 0xFFFFFF) // 10
        require(pair.factory.read(periodic + 20, "I") == ((now + ticks) & 0xFFFFFFFF,),
                "Stored interval on restart")
        dispatch(16)
    pair.call("timer_cancel", 0x1E2ABE6, repeat, budget=80000)
    pending = pair.call("timer_once", 0x1E2A626, 0, HANDLER, 100, result=True)
    pair.call("timer_cancel_once", 0x1E2ABB4, pending, budget=80000)
    # Both cancelled timers still own their static slots. A third timer
    # must stay on the heap until the task releases it outside the lock.
    available, = pair.factory.read(0x4FC0, "I")
    third = pair.call("timer_add", 0x1E2ABB6, 7, HANDLER, 40, result=True)
    dynamic, = (addr for addr in timers(pair.factory, NORMAL) if not POOL <= addr < POOL+64)
    pair.call("timer_cancel", 0x1E2ABE6, third, budget=80000)
    require(pair.factory.read(0x4FC0, "I")[0] < available, "Early release of cancelled timer")
    releases = {device: [] for device in pair.both}
    for device in pair.both:
        def release(block, *_, cpu=device):
            releases[cpu].append((block, cpu.read(LOCK_DEPTH, "I")[0]))

        device.observe_call(device.symbols.get("free", 0x1E2E340), release)
    pair.call("timer_restart", 0x1E2AB18, 0xFFFF)
    require(dispatch(25) == 0, "All three timers cancelled")
    require(all(calls == [(dynamic, 0)] for calls in releases.values()),
            "Heap timer released outside the timer lock")
    require(pair.factory.read(0x4FC0, "I") == (available,), "Cancelled timer heap leak")
    require(not drain(), "Posted callback survived cancellation")
    for i in range(9):
        pair.call("timer_once", 0x1E2A626, i, HANDLER, 30, result=True)
    require(dispatch(28) == 2, "Queue full retry")
    require(len(list(timers(pair.factory, NORMAL))) == 1, "Full queue timer")
    pair.call("task_flush", 0x25A2, budget=80000)
    dispatch(30)
    require(drain() == [8], "Callback retry")
    core, = pair.factory.read(RUNNING, "I")
    for device in pair.both:
        device.launch(b"sys_event")
    pair.call("timer_once", 0x1E2A626, 99, HANDLER, 30, result=True)
    require(dispatch(33) == 2, "Missing queue retry")
    require(dispatch(34) == 0, "Core queue fallback")
    for device in pair.both:
        device.write(RUNNING, "I", core)
        device.write(NAME, "16s", b"app_core")
    require(drain() == [99, 99], "Second delivery after a missing queue")
    check_posting(pair)
    return pair.results()


def check_posting(pair):
    from kernel import LOCK_DEPTH

    # Cancellation cannot mark the record while its callback is being
    # posted. Clear the posting byte during the second one-tick wait.
    def watch(device):
        timer, = timers(device, NORMAL)
        device.events.clear()
        device.write(timer + 30, "B", 1)

        def release(delay, *_):
            depth, = device.read(LOCK_DEPTH, "I")
            flags, = device.read(timer + 27, "B")
            device.events.append((delay, depth, flags & 1))
            if len(device.events) == 2:
                device.write(timer + 30, "B", 0)

        device.hook(device.symbols.get("task_delay", 0x1908), release)
        return timer

    handle = pair.call("timer_add", 0x1E2ABB6, 17, HANDLER, 200, result=True)
    entries = [watch(device) for device in pair.both]
    pair.call("timer_cancel", 0x1E2ABE6, handle, budget=80000)
    for timer, device in zip(entries, pair.both):
        require(device.events == [(1, 0, 0)] * 2, "Wait for post with interrupts unlocked")
        require(device.read(timer + 27, "B")[0] & 1, "Timer marked after last wait")


def compare_clock(elf, app):
    from collections import Counter
    from context import Contexts
    from machine import STRCMP
    from timers import COUNTERS, LINE, PRESCALER, READY, TIMER_RAM, start_timer_clock

    # Each attempted prescaler performs a new ROM clock lookup.
    def trace_lookup(device):
        calls = []

        def compare(left, right, *_):
            calls.append((left, right))
            return device.strcmp(left, right)

        device.hook(STRCMP, compare)
        return calls

    counts = Counter()
    covered = set()
    # Exercise the excluded 0x7fff count after both /4 and /16.
    for rate in (32000, 128000, 129000, 24000000, 48000000, 96000000, 192000000,
                 65533999, 65534000, 65535000, 65536000,
                 262135999, 262136000, 262143999, 262144000):
        windows = (*TIMER_RAM, (READY, 80), (COUNTERS, 12), (PRESCALER, 8))
        pair = MemoryPair(elf, app, windows, Contexts)
        for device in pair.both:
            start_timer_clock(device, rate)
            device.write(COUNTERS, "3I", 21, 0xFFFFFFFE, 480)
        pair.check("Timer 1 start")
        pair.call("timer_clock_stop", 0x1E0C9B6)
        original, rebuilt = (trace_lookup(device) for device in pair.both)
        pair.call("timer_clock_restart", 0x1E0C9C2)
        divisor, = pair.factory.read(PRESCALER, "I")
        require(rebuilt == original and len(original) == 4 * min(divisor + 1, 16),
                "Timer 1 ROM clock lookup sequence")
        pair.call("timer_high_add", 0x1E2A6D8, 7, HANDLER, 12, 0, result=True)
        pair.call("timer_high_once", 0x1E2ABE8, 8, HANDLER, 43, result=True)
        for _ in range(50):
            for device in pair.both:
                device.events.clear()
                device.interrupt(LINE)
            require(pair.factory.events == pair.rebuilt.events, "Expired handlers")
            pair.check("Timer 1 IRQ")
        cases, visited = pair.results()
        counts.update(cases)
        covered.update(visited)
    return counts, covered
