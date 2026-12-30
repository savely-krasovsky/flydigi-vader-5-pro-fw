"""Compare timer ownership, callbacks, auto-repeat and deferred cancellation."""

from collections import Counter

from addresses import at, field, size
from context import JIFFIES, Contexts
from kernel import LOCK_DEPTH, READY as READY_LISTS, RUNNING
from machine import STRCMP, require
from pointers import LinkedAddress
from test_diff_memory import MemoryPair
from timers import (COUNTERS, HANDLER, HIGH, HIGH_TICKS, LINE, MESSAGE, NAME, NORMAL, POOL,
                    PRESCALER, READY, SEQUENCE, TIMER1, TIMER_RAM, USER, WINDOWS, TaskTimers,
                    Timers, bind_timers, start_adc_timer, start_timer_clock, timers)

# The cancelled bit is the lowest one above the 24-bit interval.
CANCELLED = field("Timer.cancelled") + 3


class TimerPair(MemoryPair):
    def check(self, name):
        bind_timers(self, callbacks={}, owners={
            at("core_name"): "core_name", at("event_name"): "event_name",
            at("timer_name"): "timer_name"})
        self.bind_released()
        super().check(name)

    def bind_released(self):
        """Expect what is left of the task pointer of a timer in reused heap."""
        fields = self.pointer_bindings.fields
        for address, targets in list(fields.items()):
            words = LinkedAddress(*(cpu.read(address, "I")[0] for cpu in self.both))
            if words.original == words.linked or words.original in targets:
                continue
            left, right = (word.to_bytes(4, "little") for word in words)
            for target in targets.items():
                old, new = (word.to_bytes(4, "little") for word in target)
                if all(a == b or [a, b] == byte
                       for a, b, *byte in zip(left, right, old, new, strict=True)):
                    self.bind_pointer(address, words)
                    break


def test_timers(elf, app):
    pair = TimerPair(elf, app, WINDOWS, Timers)
    for device in pair.both:
        device.prepare()
    for now in (10, 0x7FFFFFFC, 0xFFFFFFFC):
        for device in pair.both:
            device.write(SEQUENCE, "H", 0xFFFE)
            device.write(HIGH_TICKS, "I", now)
        # The factory passes the callback alone. The SDK also takes a context and priority.
        first = pair.call("usr_timer_add", LinkedAddress(HANDLER, 0), HANDLER, 2, 1,
                          stage="timer_high_poll", result=True)
        second = pair.call("timer_high_once", 0x55, HANDLER, 7, result=True)
        require((first, second) == (65535, HANDLER & 65535), "Timer ID at wrap")
        for device in pair.both:
            device.write(SEQUENCE, "H", 0xFFFF)
        duplicate = pair.call("timer_high_add", 42, HANDLER, 8, 0, result=True)
        require(duplicate == second + 1, "Collision after wrap")
        pair.call("timer_high_add", 0, 0, 1, 1, result=True)
        # Both IDs can be active. The charger must cancel only its own timer.
        for device in pair.both:
            device.write(SEQUENCE, "H", first - 1)
        start_adc_timer(pair)
        user, = timers(pair.factory, USER)
        user_id, = pair.factory.read(user + field("Timer.id"), "H")
        require(user_id == first, "Per-queue timer ID")
        for step in range(13):
            for device in pair.both:
                device.write(HIGH_TICKS, "I", (now + step) & 0xFFFFFFFF)
            if step == 7:
                pair.call("usr_timer_del", first)
            if step == 8:
                require(list(timers(pair.factory, USER)) == [user], "Stopped the wrong timer")
            if step == 9:
                for timer_id in (0, second, duplicate):
                    pair.call("usr_timer_del", timer_id)
            if step == 10:
                # A stale charger ID must not fall back to the ADC queue.
                pair.call("usr_timer_del", first)
            if step == 11:
                require(list(timers(pair.factory, USER)) == [user], "ADC timer lost on retry")
                pair.call("timer_user_cancel", user_id)
            pair.call("timer_high_dispatch")
            require(pair.factory.events == pair.rebuilt.events, "Timer callback arguments or mask")
            for head in (HIGH, USER):
                expected = [pair.moved(timer) for timer in timers(pair.factory, head)]
                require(expected == list(timers(pair.rebuilt, head)),
                        "Active timers")
            pair.call("timer_high_idle", result=True)
        require(not list(timers(pair.factory, HIGH)) and not list(timers(pair.factory, USER)),
                "Leaked timers")

    # Each collision restarts the search from the head. The final timer
    # encounters three occupied IDs in reverse list order, including zero.
    for sequence, expected in ((0xFFFF, 0), (0xFFFE, 0xFFFF), (0xFFFD, 0xFFFE), (0xFFFD, 1)):
        for device in pair.both:
            device.write(SEQUENCE, "H", sequence)
        assigned = pair.call("timer_high_add", 0, 0, 2, 0, result=True)
        require(assigned == expected, "Repeated timer ID collision across zero")
    check_exhaustion(pair)
    return pair.results()


def check_exhaustion(pair):
    # Both static slots are occupied. A failed fallback allocation must
    # leave the timer sequence and all three lists alone.
    def reject(device):
        def fail(length, *_):
            device.events.append((length, device.read(LOCK_DEPTH, "I")[0]))
            return 0

        device.hook("malloc", fail)
        device.events.clear()

    for device in pair.both:
        reject(device)
    previous = [[cpu.load(base, length) for base, length in WINDOWS] for cpu in pair.both]
    for name, args in (("timer_high_add", (1, HANDLER, 17, 1)), ("timer_once", (2, HANDLER, 3)),
                       ("timer_add", (3, HANDLER, 23)), ("usr_timer_add", ())):
        if args:
            require(pair.call(name, *args, result=True) == 0,
                    f"{name} returned a timer after allocation failure")
        else:
            start_adc_timer(pair)
        for device, snapshot in zip(pair.both, previous, strict=True):
            require(device.events == [(size("Timer"), 0)],
                    f"{name} allocation under the timer lock")
            require([device.load(base, length) for base, length in WINDOWS] == snapshot,
                    f"{name} changed state on allocation failure")
            device.events.clear()


def test_tasks(elf, app):
    pair = TimerPair(elf, app, (*WINDOWS, (JIFFIES, 4), (READY, size("Queue")),
                                (at("mailboxes"), 8), (READY_LISTS, 268), (at("free_list"), 8),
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
        pair.call("os_taskq_post_type", NAME, 0x400002, 0, 0, result=True)
        pair.call("task_wait", MESSAGE, result=True, budget=80000)
        require(pair.factory.events == pair.rebuilt.events, "Timer delivery")
        return pair.factory.events

    require(dispatch(10) == 0, "Empty timer list")
    repeat = pair.call("timer_add", 4, HANDLER, 33, result=True)
    for delay in (0, 1, 2, 3, 10, 20):
        pair.call("timer_once", delay, HANDLER, delay, result=True)
    pair.call("timer_set_argument", repeat, 42)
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
        pair.call("timer_modify", repeat, delay)
        require(pair.factory.read(periodic + field("Timer.deadline"), "I") ==
                ((now + delay // 10) & 0xFFFFFFFF,),
                "Full interval on modify")
        pair.call("timer_restart", repeat)
        ticks = (delay & 0xFFFFFF) // 10
        require(pair.factory.read(periodic + field("Timer.deadline"), "I") ==
                ((now + ticks) & 0xFFFFFFFF,),
                "Stored interval on restart")
        dispatch(16)
    pair.call("timer_cancel", repeat, budget=80000)
    pending = pair.call("timer_once", 0, HANDLER, 100, result=True)
    pair.call("timer_cancel_once", pending, budget=80000)
    # Both cancelled timers still own their static slots. A third timer
    # must stay on the heap until the task releases it outside the lock.
    available, = pair.factory.read(at("heap_available"), "I")
    third = pair.call("timer_add", 7, HANDLER, 40, result=True)
    dynamic, = (addr for addr in timers(pair.factory, NORMAL)
                if not POOL <= addr < POOL + 2*size("Timer"))
    pair.call("timer_cancel", third, budget=80000)
    require(pair.factory.read(at("heap_available"), "I")[0] < available,
            "Early release of cancelled timer")
    releases = {device: [] for device in pair.both}
    for device in pair.both:
        def release(block, *_, cpu=device):
            releases[cpu].append((block, cpu.read(LOCK_DEPTH, "I")[0]))

        device.observe_call("free", release)
    pair.call("timer_restart", 0xFFFF)
    require(dispatch(25) == 0, "All three timers cancelled")
    require(all(calls == [(dynamic, 0)] for calls in releases.values()),
            "Heap timer released outside the timer lock")
    require(pair.factory.read(at("heap_available"), "I") == (available,),
            "Cancelled timer heap leak")
    require(not drain(), "Posted callback survived cancellation")
    for i in range(9):
        pair.call("timer_once", i, HANDLER, 30, result=True)
    require(dispatch(28) == 2, "Queue full retry")
    require(len(list(timers(pair.factory, NORMAL))) == 1, "Full queue timer")
    pair.call("task_flush", budget=80000)
    dispatch(30)
    require(drain() == [8], "Callback retry")
    core, = pair.factory.read(RUNNING, "I")
    for device in pair.both:
        device.launch(b"sys_event")
    pair.call("timer_once", 99, HANDLER, 30, result=True)
    require(dispatch(33) == 2, "Missing queue retry")
    require(dispatch(34) == 0, "Core queue fallback")
    for device in pair.both:
        device.write(RUNNING, "I", core)
        device.write(NAME, "16s", b"app_core")
    require(drain() == [99, 99], "Second delivery after a missing queue")
    check_posting(pair)
    return pair.results()


def check_posting(pair):
    # Cancellation cannot mark the record while its callback is being
    # posted. Clear the posting byte during the second one-tick wait.
    def watch(device):
        timer, = timers(device, NORMAL)
        device.events.clear()
        device.write(timer + field("Timer.posting"), "B", 1)

        def release(delay, *_):
            depth, = device.read(LOCK_DEPTH, "I")
            flags, = device.read(timer + CANCELLED, "B")
            device.events.append((delay, depth, flags & 1))
            if len(device.events) == 2:
                device.write(timer + field("Timer.posting"), "B", 0)

        device.hook("os_time_dly", release)
        return timer

    handle = pair.call("timer_add", 17, HANDLER, 200, result=True)
    entries = [watch(device) for device in pair.both]
    pair.call("timer_cancel", handle, budget=80000)
    for timer, device in zip(entries, pair.both):
        require(device.events == [(1, 0, 0)] * 2, "Wait for post with interrupts unlocked")
        require(device.read(timer + CANCELLED, "B")[0] & 1, "Timer marked after last wait")


def test_clock(elf, app):
    def tick(pair):
        for device in pair.both:
            device.events.clear()
            device.interrupt(LINE)
        require(pair.factory.events == pair.rebuilt.events, "Expired handlers")
        pair.check("Timer 1 IRQ")
        return pair.factory.events

    # Each attempted prescaler performs a new ROM clock lookup.
    def trace_lookup(device):
        calls = []

        def compare(left, right, *_):
            calls.append(tuple(device.load(name, device.strlen(name)) for name in (left, right)))
            return device.strcmp(left, right)

        device.hook(STRCMP, compare)
        return calls

    counts = Counter()
    covered = set()
    # Exercise the excluded 0x7fff count after both /4 and /16.
    for rate in (32000, 128000, 129000, 24000000, 48000000, 96000000, 192000000,
                 65533999, 65534000, 65535000, 65536000,
                 262135999, 262136000, 262143999, 262144000):
        windows = (*TIMER_RAM, (READY, size("Queue")), (COUNTERS, 12), (PRESCALER, 8))
        pair = TimerPair(elf, app, windows, Contexts)
        for device in pair.both:
            start_timer_clock(device, rate)
            device.write(COUNTERS, "3I", 21, 0xFFFFFFFE, 480)
        pair.check("Timer 1 start")
        pair.call("timer_clock_stop")
        original, rebuilt = (trace_lookup(device) for device in pair.both)
        pair.call("timer_clock_restart")
        divisor, = pair.factory.read(PRESCALER, "I")
        require(rebuilt == original and len(original) == 4 * min(divisor + 1, 16),
                "Timer 1 ROM clock lookup sequence")
        periodic = pair.call("timer_high_add", 7, HANDLER, 12, 0, result=True)
        pair.call("timer_high_once", 8, HANDLER, 43, result=True)
        for _ in range(50):
            tick(pair)
        pair.call("usr_timer_del", periodic)

        # SI rounds a 3 ms period down to one 2 ms tick. Timer 1 keeps
        # counting after the last callback has been removed.
        short = pair.call("timer_high_add", 9, HANDLER, 3, 0, result=True)
        for _ in range(2):
            require(tick(pair) == [9], "Periodic 3 ms callback")
        pair.call("usr_timer_del", short)
        for _ in range(2):
            require(not tick(pair), "Cancelled timer fired")
            require(pair.factory.regs[TIMER1] & 1, "Timer 1 stopped with an empty queue")
        cases, visited = pair.results()
        counts.update(cases)
        covered.update(visited)
    return counts, covered
