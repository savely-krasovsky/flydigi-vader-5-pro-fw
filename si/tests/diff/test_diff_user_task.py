"""Supply messages to user_main and observe all outbound requests."""

import itertools
import random

from addresses import field
from board import CONTROLLER, Board, controller
from machine import RETURN, require
from test_diff_host_init import put
from test_diff_kernel import KernelPair

START, TICK, STOP = 0x400001, 0x400003, 0x400007
STATE_SIZE = 1900  # The part of the Controller that a tick can change.


class User(Board):
    def start(self):
        self.delay_change = None
        self.after_sample = None
        self.indicator_edges = None
        self.indicator_cycle = None
        self.link_delay = 0
        self.retry_interrupt = None
        self.page_change = None
        self.service_change = None
        self.reconnect_target = None
        self.hook("gamepad_service", lambda *_: self.event("gamepad"))
        self.hook("render_tick", lambda *_: self.event("render"))
        self.hook("radio_random_page", self.page)
        wait = self.symbols["task_wait"]
        self.stops = (wait, wait+0x2000000)
        for pc in self.stops:
            self.cpu.add_breakpoint(pc)
        self.cpu.set_reg("sp", self.call_stack)
        self.cpu.set_reg("rets", RETURN)
        self.terminated = False
        self.cpu.pc = self.symbols["user_task"]
        self.resume(self.cpu.pc, 2000, self.stops)
        require(self.call_stack - self.cpu.r[0] == 40, "User inbox at top of task workspace")

    def event(self, *fields):
        super().event(*fields)
        if fields == ("gamepad",):
            self.reconnect_target = None
        if self.delay_change is not None:
            ticks, address, fmt, value = self.delay_change
            if fields == ("delay", ticks):
                self.write(address, fmt, value)
                self.delay_change = None

    def page(self, peer, timeout, *_):
        require(self.call_stack - peer == 8, "Page address immediately after eight message words")
        self.event("page", self.load(peer, 6), timeout)

    def interrupt_retry(self, name, phase, timeout, action):
        # A link notification may arrive before the radio request returns.
        self.event(name, *self.read(controller("retry_phase"), "B"),
                   *self.read(controller("retry_ticks"), "H"))
        self.write(controller("retry_phase"), "B", phase)
        self.write(controller("retry_ticks"), "H", timeout)
        self.write(controller("retry_action"), "B", action)

    def run(self, count):
        if self.reconnect_target is not None:
            # Count executed instructions after the time update until
            # gamepad_service. The radio callback itself is a hook.
            armed = self.read(controller("reconnect_time"), "H") == (self.reconnect_target,)
            steps = super().run(1)
            if armed:
                self.reconnect_steps += steps
            return steps
        if self.after_sample is not None:
            steps = super().run(1)
            # Arm the marker at the indicator or reconnect clock update.
            # The register carrying it can differ between the two builds.
            address, fmt, value, change = self.after_sample
            if not self.armed:
                clock, width, tick = self.sample_at
                if self.read(clock, width) == (tick,):
                    require(value not in self.cpu.r, "Unique sample marker")
                    self.write(address, fmt, value)
                    self.armed = True
            elif value in self.cpu.r:
                self.after_sample = None
                change(self)
            return steps
        if self.indicator_cycle is not None:
            steps = super().run(1)
            sample = self.read(controller("indicator_mask"), "B4xB")
            if sample != self.indicator_cycle[-1]:
                self.indicator_cycle.append(sample)
            return steps
        if self.indicator_edges is not None:
            if self.cpu.pc == self.symbols["indicator_refresh"]:
                self.indicator_edges.append(self.read(controller("indicator_ticks"), "2B"))
            return super().run(1)
        if self.page_change is not None:
            steps = super().run(1)
            if self.read(self.call_stack - 8 + self.page_change, "B")[0]:
                self.store(controller("peer_address"), b"123456")
                self.page_change = None
            return steps
        if self.service_change is not None:
            steps = super().run(1)
            # Observe the period operand after the time update without
            # relying on a particular code address or register allocation.
            if self.read(controller("reconnect_time"), "H") == (300,):
                if not self.service_started:
                    require(100 not in self.cpu.r, "Unambiguous reconnect period")
                    self.service_started = True
                elif 100 in self.cpu.r:
                    self.write(controller("service_requested"), "B", self.service_change)
                    self.service_change = None
            return steps
        if self.retry_interrupt is None:
            return super().run(count)
        steps = super().run(1)
        phase, action, delay = self.read(controller("retry_phase"), "BxBB")
        if delay == 40:
            # A link notification can change retry_delay between the
            # radio request arming it and the first countdown tick.
            self.event("armed", phase, action, delay)
            self.write(controller("retry_delay"), "B", self.retry_interrupt)
            self.retry_interrupt = None
        return steps

    def change_link(self, linked, before_idle):
        # The indicator time byte advances between the disabled flag check
        # and the first peer check. Switch the link at that observable write.
        c = self.cpu
        require(self.resume(c.pc, 10000, (self.motion,)) == self.motion, "Motion sampling")
        c.pc = c.get_reg("rets")
        for _ in range(48):
            require(c.step() == 1, "Indicator timer stalled")
            if self.read(controller("indicator_time"), "B") == (1,):
                break
        else:
            raise AssertionError("Missing indicator timer update")
        for _ in range(self.link_delay):
            require(c.step() == 1, "Indicator link sample stalled")
        self.link_delay = 0
        if before_idle:
            # Recognize the first flags load independently of register allocation.
            flags = (1 << 19) | (1 << 20)
            require(flags not in c.r, "Unambiguous pending page flags")
            self.write(controller("flags"), "I", flags)
            for _ in range(32):
                require(c.step() == 1, "First peer check stalled")
                if flags in c.r:
                    break
            else:
                raise AssertionError("Missing first peer check")
        self.write(controller("flags"), "I", linked << 13)

    def deliver(self, code, result, linked=None, before_idle=False):
        c = self.cpu
        self.events.clear()
        require(c.pc in self.stops, "User mailbox wait")
        self.write(c.r[0], "I", code)
        c.set_reg(0, result)
        c.pc = c.get_reg("rets")
        if linked is not None:
            self.change_link(linked, before_idle)
        self.resume(c.pc, 30000, self.stops)
        require(c.pc in self.stops, "Return to mailbox")


def test_user_task(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, STATE_SIZE),), User)
    rng = random.Random(0x1E0A76E)
    for cpu in pair.both:
        cpu.start()

    def tick(state, code=TICK, result=13, pin=0, linked=None, before_idle=False, *, on_delay=None):
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.pins[0] = pin
            cpu.delay_change = on_delay
            cpu.deliver(code, result, linked, before_idle)
        pair.check("user_task")
        if on_delay is not None:
            require(all(cpu.delay_change is None for cpu in pair.both), "Task delay reached")
        a, b = pair.both
        require(a.events == b.events, f"Service sequence {a.events} != {b.events}")
        return a.events

    data = bytearray(STATE_SIZE)
    put(data, stopping=1)
    again = ("post", b"user_main", TICK, 0, 0)
    stop = ("post", b"user_main", STOP, 0, 0)
    paused = [("delay", 1), ("delay", 2), again]
    require(tick(data, START) == [("delay", 1), again], "First tick")
    stopped = 1, controller("stopping"), "B", 0x80
    require(tick(data, START, on_delay=stopped) == [("delay", 1), again] and
            pair.factory.read(controller("stopping"), "B") == (0x80,),
            "Clear stop before startup delay")
    require(tick(data) == [("delay", 1), stop], "Stop request")
    require(not tick(data, STOP) and not tick(data, result=22), "Ignored messages")
    put(data, stopping=0, input_paused_for_update=1)
    for count in (0, 99, 100, 101, 0xffffffff):
        put(data, update_pause_count=count)
        require(tick(data) == paused, "Update pause")
        elapsed = (count + 1) & 0xffffffff
        paused_ticks = elapsed if elapsed <= 100 else 0
        require(pair.factory.read(controller("update_pause_count"), "I") == (paused_ticks,) and
                pair.factory.read(controller("input_paused_for_update"), "B") ==
                (int(elapsed <= 100),),
                f"Update pause counter after {count}")

    # Both state bytes accept any nonzero value. Stop takes precedence
    # when both requests arrive before the one-tick delay returns.
    for marker in (2, 0x80, 0xff):
        data = bytearray(STATE_SIZE)
        put(data, input_paused_for_update=marker)
        require(tick(data, on_delay=(1, controller("stopping"), "B", marker)) ==
                [("delay", 1), stop],
                "Stop before update pause")
        require(tick(data, on_delay=(2, controller("update_pause_count"), "I", 100)) == paused and
                pair.factory.read(controller("input_paused_for_update"), "B") == (0,),
                "Counter sampled after delay")
        put(data, input_paused_for_update=0)
        require(tick(data, on_delay=(1, controller("input_paused_for_update"), "B", marker)) ==
                paused, "New update pause")

    for phase, timeout, delay, action, pending in itertools.product(
            range(5), (0, 1, 2), (0, 1, 2), (0, 1, 2), (0, 1)):
        data = bytearray(STATE_SIZE)
        put(data, mode=18, retry_phase=phase, retry_action=action, retry_delay=delay,
            disconnect_pending=pending, peer_address=b"ABCDEF", retry_ticks=timeout)
        events = tick(data)
        if phase == 0 and delay == 1 and action == 2:
            require(("page", b"FEDCBA", 1000) in events, "Vendor page in controller byte order")

    # A link event can replace the peer while the task prepares the
    # reverse-order page address. The first pair is read before byte zero
    # is stored. The remaining four are read before byte two is stored.
    for index in range(6):
        data = bytearray(STATE_SIZE)
        put(data, mode=18, retry_action=2, retry_delay=1, peer_address=b"ABCDEF")
        for cpu in pair.both:
            cpu.store(cpu.call_stack - 8, bytes(6) + b"\xa5\x5a")
            cpu.page_change = index
        events = tick(data)
        require(all(cpu.page_change is None for cpu in pair.both), "Page address copy")
        require(all(cpu.load(cpu.call_stack - 2, 2) == b"\xa5\x5a" for cpu in pair.both),
                "Only six bytes of the page workspace are used")
        expected = b"FE4321" if index < 2 else b"FEDCBA"
        require(("page", expected, 1000) in events, "Peer update during paging")

    # Low battery refreshes on the falling edge. Searching, charging
    # and an unassigned profile refresh on the rising edge.
    for linked, charging, profile in ((0, 0, 1), (1, 1, 1), (1, 0, 16), (1, 0, 1)):
        for reverse in (0, 1):
            data = bytearray(STATE_SIZE)
            put(data, profile_mask=profile, charge_level=1, indicator_ticks=50,
                indicator_reverse=reverse, charge_active=charging, flags=linked << 13)
            for cpu in pair.both:
                cpu.indicator_edges = []
            tick(data)
            falling = linked and not charging and profile < 16
            expected = [(0, 1 - reverse)] if reverse == falling else []
            for cpu in pair.both:
                require(cpu.indicator_edges == expected, f"Indicator edge {expected}")
                require(cpu.read(controller("indicator_ticks"), "2B") == (0, 1 - reverse),
                        "Indicator phase")
                cpu.indicator_edges = None

    # A searching Switch pad advances when the timer exceeds its period.
    # The shifted mask is visible before the correction at each end.
    fields = [field(f"Controller.{name}")
              for name in ("indicator_mask", "indicator_ticks", "indicator_reverse")]
    data = bytearray(STATE_SIZE)
    put(data, indicator_mask=1, mode=18, indicator_period=1)
    for cpu in pair.both:
        cpu.indicator_cycle = [(1, 0)]
    for mask, reverse in ((2, 0), (4, 0), (8, 0), (4, 1), (2, 1), (1, 1), (2, 0)):
        tick(data)
        held = pair.factory.load(CONTROLLER, len(data))
        require([held[i] for i in fields] == [data[fields[0]], 1, data[fields[2]]],
                "Hold on period")
        tick(held)
        data = pair.factory.load(CONTROLLER, len(data))
        require([data[i] for i in fields] == [mask, 0, reverse], "Advance on next tick")
    for cpu in pair.both:
        require(cpu.indicator_cycle == [(1, 0), (2, 0), (4, 0), (8, 0), (16, 0), (4, 0), (4, 1),
                                        (2, 1), (1, 1), (0, 1), (2, 1), (2, 0)],
                "Switch indicator reversals")
        cpu.indicator_cycle = None

    def sample(data, address, marker, change, *, clock=(controller("indicator_time"), "B", 1),
               fmt="B"):
        for cpu in pair.both:
            cpu.armed = False
            cpu.sample_at = clock
            cpu.after_sample = address, fmt, marker, change
        events = tick(data)
        require(all(cpu.after_sample is None for cpu in pair.both), f"Shared sample at {address}")
        return events

    # Wake mode still samples the indicator byte. A mode change at that
    # read affects the reconnect timer but comes too late for this blink.
    for mode in (7, 0x107):
        data = bytearray(STATE_SIZE)
        put(data, service_divider=9, pending_mode=mode, reconnect_time=20)
        sample(data, controller("indicator_mode"), 0xa4,
               lambda cpu: cpu.write(controller("pending_mode"), "I", 2))
        require(pair.factory.read(controller("reconnect_time"), "H") == (1,),
                "Idle reconnect timer")
        phase = (1, 0) if mode == 7 else (0, 1)
        require(pair.factory.read(controller("indicator_ticks"), "BB") == phase,
                "Retained wake mode")

    # Idle samples both charge fields even with the charger unplugged
    # and before the first blink. Debounce observes the newer connection.
    for charging, elapsed in itertools.product((0, 1), (0, 49, 50)):
        data = bytearray(STATE_SIZE)
        put(data, charge_samples=4, indicator_ticks=elapsed, charge_active=charging,
            pending_mode=2)
        sample(data, controller("charge_level"), 0xb7,
               lambda cpu: cpu.write(controller("charge_active"), "B", 1 - charging))
        expected = (4, 0) if charging else (3, 0xb7)
        require(pair.factory.read(controller("charge_samples"), "2B") == expected,
                "Charge debounce")
        require(pair.factory.read(controller("indicator_reverse"), "B") ==
                (charging and elapsed == 50,),
                "Retained charge state")

    # PA8 shares the first power contact. PA9 must not affect the charge
    # filter. A low sample counts down to zero before the level changes.
    for pa9 in (0, 1 << 9):
        for active, pa8, samples, level, expected in (
            (0, 1, 9, 2, (9, 0)),
            (1, 1, 8, 1, (9, 1)),
            (1, 1, 9, 1, (10, 2)),
            (1, 1, 10, 2, (10, 2)),
            (1, 0, 1, 2, (0, 2)),
            (1, 0, 0, 2, (0, 1)),
        ):
            data = bytearray(STATE_SIZE)
            put(data, charge_active=active, charge_samples=samples, charge_level=level)
            tick(data, pin=pa9 | (pa8 << 8))
            require(pair.factory.read(controller("charge_samples"), "2B") == expected,
                    "Charge level follows PA8 only")

    # The radio can arm a new delay when the disconnect bit is sampled.
    # The sample occurs on every countdown tick, including the last one.
    for remaining in (1, 2, 3, 255, 65535):
        data = bytearray(STATE_SIZE)
        put(data, mode=18, retry_phase=3, retry_ticks=remaining)
        sample(data, controller("disconnect_pending"), 0xd9,
               lambda cpu: cpu.write(controller("retry_delay"), "B", 4))
        require(pair.factory.read(controller("retry_delay"), "B") == (3,), "New retry delay")
        require(pair.factory.read(controller("retry_ticks"), "H") == (remaining - 1,),
                "Retry count")

    for linked, charging, pending, level, fast in itertools.product(
            (0, 1), (0, 1), (0, 2, 4, 7), (0, 1, 2, 3, 4), (0, 1)):
        for n in range(10):
            data = bytearray(rng.randbytes(STATE_SIZE))
            put(data, stopping=0, input_paused_for_update=0, indicator_mode=0)
            put(data, mode=rng.choice((15, 18, 19, 20)), battery_level=level,
                charge_active=charging, profile_mask=rng.choice((3, 15, 16)))
            put(data, indicator_mask=1 << (n % 4), indicator_time=n, charge_samples=n,
                charge_level=n % 3, indicator_ticks=rng.choice((0, 25, 50, 255)),
                indicator_reverse=n % 2, service_divider=9)
            put(data, indicator_period=25, peer_state=0, disconnect_pending=0,
                service_requested=fast, flags=linked << 13, pending_mode=pending,
                reconnect_time=rng.choice((0, 99, 599, 600, 699, 65535)))
            events = tick(data, pin=(n % 2) << 8)
            require(events[-3:] == [("gamepad",), ("render",), again], "Tick order")

    for cpu in pair.both:
        cpu.hook("bluetooth_disconnect",
                 lambda *_, cpu=cpu: cpu.interrupt_retry("disconnect", 1, 37, 3))
        cpu.hook("bluetooth_connect",
                 lambda *_, cpu=cpu: cpu.interrupt_retry("connect", 3, 37, 3))
    for previous, requested in itertools.product((0, 98, 99, 100, 199, 499, 599, 600, 699, 65535),
                                                 (0, 1, 2, 255)):
        data = bytearray(STATE_SIZE)
        put(data, service_divider=9, service_requested=requested, reconnect_time=previous,
            pending_mode=4)
        elapsed = (previous + 1) & 65535
        for cpu in pair.both:
            cpu.reconnect_target = elapsed
            cpu.reconnect_steps = 0
        events = tick(data)
        a, b = pair.both
        require(a.reconnect_target is b.reconnect_target is None and
                a.reconnect_steps > 0 and b.reconnect_steps > 0,
                f"Gamepad dispatch after reconnect tick {elapsed} with request {requested}")
        expected = bool(requested) and elapsed <= 600 and elapsed % 100 == 0
        require(any(event[0] == "connect" for event in events) == expected, "Reconnect window")

    for requested in (0, 1, 2, 255):
        data = bytearray(STATE_SIZE)
        put(data, service_divider=9, service_requested=requested, reconnect_time=299,
            pending_mode=4)
        for cpu in pair.both:
            cpu.service_started = False
            cpu.service_change = not requested
        events = tick(data)
        require(all(cpu.service_change is None for cpu in pair.both), "Reconnect interval")
        require(any(event[0] == "connect" for event in events) == bool(requested),
                "Service request sampled before checking the reconnect interval")

    reconnect = (controller("reconnect_time"), "H", 100)

    def reconnect_due():
        data = bytearray(STATE_SIZE)
        put(data, service_divider=9, service_requested=1, reconnect_time=99, pending_mode=4)
        return data

    def clear_peer(cpu):
        cpu.write(controller("disconnect_pending"), "B", 0)
        cpu.write(controller("peer_state"), "B", 0)

    # A pending disconnect still samples the peer byte. Clearing both
    # at that point leaves the new request armed and restarts the window.
    for disconnect in (0, 1, 2, 0x80):
        data = reconnect_due()
        put(data, disconnect_pending=disconnect, service_requested=0)
        sample(data, controller("peer_state"), 0xb7, clear_peer, clock=reconnect)
        require(pair.factory.read(controller("reconnect_time"), "H") == (0,) and
                pair.factory.read(controller("service_requested"), "B") == (1,),
                "Restart the reconnect window")

    # The flags and mode are separate samples. Entering Flashplay between
    # them blocks the connection. Returning to Switch mode permits the
    # call unless paging was active at the first sample.
    for paging, (previous, mode) in itertools.product((0, 1), ((18, 20), (20, 18))):
        data = reconnect_due()
        put(data, mode=previous)
        flags = (1 << 13) | (paging << 19)
        events = sample(data, controller("flags"), flags,
                        lambda cpu: cpu.write(controller("mode"), "B", mode),
                        clock=reconnect, fmt="I")
        require(any(event[0] == "connect" for event in events) == (not paging and mode == 18),
                "Mode sampled after the page flag")

    data = reconnect_due()
    put(data, flags=1 << 19)
    events = sample(data, controller("mode"), 18,
                    lambda cpu: cpu.write(controller("flags"), "I", 0), clock=reconnect)
    require(not any(event[0] == "connect" for event in events), "Keep the sampled page flag")

    for phase, pending in itertools.product((3, 2, 1), (0, 1, 2)):
        data = bytearray(STATE_SIZE)
        put(data, mode=18, retry_phase=phase, disconnect_pending=pending, retry_ticks=1)
        events = tick(data)
        if phase == 3 and pending & 1:
            require(events == [("delay", 1), ("gamepad",), ("render",), again],
                    "Pending disconnect")
            continue
        name = "connect" if phase == 2 else "disconnect"
        require(events[1] == (name, phase, 0), "Expired retry timer at radio call")
        if phase == 2:
            require(pair.factory.read(controller("retry_ticks"), "H") == (0,),
                    "Page timeout cleared again")
        else:
            action = 2 if phase == 1 else 1
            require(pair.factory.read(controller("retry_action"), "BB") == (action, 39),
                    "Next retry phase")

    for phase, replacement in itertools.product((1, 3), (0, 1, 10)):
        data = bytearray(STATE_SIZE)
        put(data, mode=18, retry_phase=phase, retry_ticks=1)
        for cpu in pair.both:
            cpu.retry_interrupt = replacement
        events = tick(data)
        armed_phase, action = (0, 2) if phase == 1 else (1, 1)
        require(("armed", armed_phase, action, 40) in events, "Retry state before first tick")
        require(pair.factory.read(controller("retry_phase"), "BxBB") == (0, action, 39),
                "First tick consumes the armed duration")

    for cpu in pair.both:
        cpu.motion = cpu.symbols["motion_push"]
        cpu.cpu.add_breakpoint(cpu.motion)
    for linked, reverse, mask in itertools.product((0, 1), (0, 1), (16, 32, 255)):
        data = bytearray(STATE_SIZE)
        put(data, profile_mask=mask, indicator_ticks=25, indicator_reverse=reverse, pending_mode=2,
            flags=(1 - linked) << 13)
        tick(data, linked=linked)
        require(pair.factory.read(controller("indicator_reverse"), "B") == (reverse ^ linked,),
                "Indicator follows updated link")

    for reverse, period in itertools.product((0, 1), (0, 25, 26, 255)):
        data = bytearray(STATE_SIZE)
        put(data, indicator_ticks=25, indicator_reverse=reverse, indicator_period=period,
            pending_mode=2)
        tick(data, linked=1, before_idle=True)
        require(pair.factory.read(controller("indicator_reverse"), "B") ==
                (reverse ^ (period < 26),),
                "Link change before idle indication")

    # Move the link notification one instruction at a time from the indicator
    # time write. Between the two peer samples it skips the idle return and
    # advances the Switch mask. Before both it takes the linked blink path, and
    # after both it leaves the idle timer running.
    data = bytearray(STATE_SIZE)
    put(data, profile_mask=16, indicator_mask=1, mode=18)
    put(data, indicator_ticks=25, indicator_period=25, pending_mode=2)
    linked, searching, idle = (1, 0, 1), (2, 0, 0), (1, 26, 0)
    for cpu in pair.both:
        phases = []
        for delay in range(40):
            cpu.store(CONTROLLER, data)
            cpu.link_delay = delay
            cpu.deliver(TICK, 13, 1)
            phase = cpu.read(controller("indicator_mask"), "B3xBB")
            if phase not in phases[-1:]:
                phases.append(phase)
        require(phases == [linked, searching, idle], f"Link notification phases {phases}")
    return pair.results()
