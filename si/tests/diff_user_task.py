"""Supply messages to user_main and observe all outbound requests."""

import itertools
import random
from struct import pack_into

from board import Board, CONTROLLER
from diff_kernel import KernelPair
from machine import RETURN, require

START, TICK, STOP = 0x400001, 0x400003, 0x400007


class User(Board):
    # Include the task's pointer slot, eight inbox words and page address.
    ordered_windows = ((CONTROLLER, 6712), (Board.call_stack - 44, 44))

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
        self.hook(self.symbols.get("gamepad_service", 0x1E084B8), lambda *_: self.event("gamepad"))
        self.hook(self.symbols.get("render_tick", 0x1E0A59C), lambda *_: self.event("render"))
        self.hook(self.symbols.get("radio_random_page", 0x1E21C3E), self.page)
        wait = self.symbols.get("task_wait", 0x2646)
        self.stops = (wait, wait+0x2000000)
        for pc in self.stops:
            self.cpu.add_breakpoint(pc)
        self.cpu.set_reg("sp", self.call_stack)
        self.cpu.set_reg("rets", RETURN)
        self.terminated = False
        self.cpu.pc = self.symbols.get("user_task", 0x1E0A76E)
        self.resume(self.cpu.pc, 2000, self.stops)
        require(self.call_stack - self.cpu.r[0] == 40, "User inbox at top of task workspace")

    def event(self, *fields):
        super().event(*fields)
        if fields == ("gamepad",):
            self.reconnect_target = None
        if self.delay_change is not None:
            ticks, offset, fmt, value = self.delay_change
            if fields == ("delay", ticks):
                self.write(CONTROLLER + offset, fmt, value)
                self.delay_change = None

    def page(self, peer, timeout, *_):
        require(self.call_stack - peer == 8, "Page address immediately after eight message words")
        self.event("page", self.load(peer, 6), timeout)

    def interrupt_retry(self, name, phase, timeout, action):
        # A link notification may arrive before the radio request returns.
        self.event(name, *self.read(CONTROLLER + 102, "B"), *self.read(CONTROLLER + 218, "H"))
        self.write(CONTROLLER + 102, "B", phase)
        self.write(CONTROLLER + 218, "H", timeout)
        self.write(CONTROLLER + 104, "B", action)

    def run(self, count):
        if self.reconnect_target is not None:
            # Count executed instructions after the time update until
            # gamepad_service. The radio callback itself is a hook.
            armed = self.read(CONTROLLER + 158, "H") == (self.reconnect_target,)
            steps = super().run(1)
            if armed:
                self.reconnect_steps += steps
            return steps
        if self.after_sample is not None:
            steps = super().run(1)
            # Arm the marker at the indicator or reconnect clock update.
            # The register carrying it can differ between the two builds.
            offset, fmt, value, change = self.after_sample
            if not self.armed:
                clock, width, tick = self.sample_at
                if self.read(CONTROLLER + clock, width) == (tick,):
                    require(value not in self.cpu.r, "Unique sample marker")
                    self.write(CONTROLLER + offset, fmt, value)
                    self.armed = True
            elif value in self.cpu.r:
                self.after_sample = None
                change(self)
            return steps
        if self.indicator_cycle is not None:
            steps = super().run(1)
            sample = self.read(CONTROLLER + 50, "B4xB")
            if sample != self.indicator_cycle[-1]:
                self.indicator_cycle.append(sample)
            return steps
        if self.indicator_edges is not None:
            if self.cpu.pc == self.symbols.get("indicator_refresh", 0x1E04A1A):
                self.indicator_edges.append(self.read(CONTROLLER + 54, "2B"))
            return super().run(1)
        if self.page_change is not None:
            steps = super().run(1)
            if self.read(self.call_stack - 8 + self.page_change, "B")[0]:
                self.store(CONTROLLER + 626, b"123456")
                self.page_change = None
            return steps
        if self.service_change is not None:
            steps = super().run(1)
            # Observe the period operand after the time update without
            # relying on a particular code address or register allocation.
            if self.read(CONTROLLER + 158, "H") == (300,):
                if not self.service_started:
                    require(100 not in self.cpu.r, "Unambiguous reconnect period")
                    self.service_started = True
                elif 100 in self.cpu.r:
                    self.write(CONTROLLER + 512, "B", self.service_change)
                    self.service_change = None
            return steps
        if self.retry_interrupt is None:
            return super().run(count)
        steps = super().run(1)
        phase, action, delay = self.read(CONTROLLER + 102, "BxBB")
        if delay == 40:
            # A link notification can change retry_delay between the
            # radio request arming it and the first countdown tick.
            self.event("armed", phase, action, delay)
            self.write(CONTROLLER + 105, "B", self.retry_interrupt)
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
            if self.read(CONTROLLER + 51, "B") == (1,):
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
            self.write(CONTROLLER + 328, "I", flags)
            for _ in range(32):
                require(c.step() == 1, "First peer check stalled")
                if flags in c.r:
                    break
            else:
                raise AssertionError("Missing first peer check")
        self.write(CONTROLLER + 328, "I", linked << 13)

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


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 1900),), User)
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

    data = bytearray(1900)
    data[352] = 1
    again = ("post", b"user_main", TICK, 0, 0)
    stop = ("post", b"user_main", STOP, 0, 0)
    suspended = [("delay", 1), ("delay", 2), again]
    require(tick(data, START) == [("delay", 1), again], "First tick")
    require(tick(data, START, on_delay=(1, 352, "B", 0x80)) == [("delay", 1), again] and
            pair.factory.read(CONTROLLER + 352, "B") == (0x80,), "Clear stop before startup delay")
    require(tick(data) == [("delay", 1), stop], "Stop request")
    require(not tick(data, STOP) and not tick(data, result=22), "Ignored messages")
    data[352], data[96] = 0, 1
    for count in (0, 99, 100, 101, 0xffffffff):
        pack_into("<I", data, 356, count)
        require(tick(data) == suspended, "USB suspension")
        elapsed = (count + 1) & 0xffffffff
        require(pair.factory.read(CONTROLLER + 356, "I") == (elapsed if elapsed <= 100 else 0,)
                and pair.factory.read(CONTROLLER + 96, "B") == (int(elapsed <= 100),),
                f"USB suspension counter after {count}")

    # Both state bytes accept any nonzero value. Stop takes precedence
    # when both requests arrive before the one-tick delay returns.
    for marker in (2, 0x80, 0xff):
        data = bytearray(1900)
        data[96] = marker
        require(tick(data, on_delay=(1, 352, "B", marker)) == [("delay", 1), stop],
                "Stop before suspend")
        require(tick(data, on_delay=(2, 356, "I", 100)) == suspended and
                pair.factory.read(CONTROLLER + 96, "B") == (0,), "Counter sampled after delay")
        data[96] = 0
        require(tick(data, on_delay=(1, 96, "B", marker)) == suspended, "New suspension request")

    for phase, timeout, delay, action, pending in itertools.product(
            range(5), (0, 1, 2), (0, 1, 2), (0, 1, 2), (0, 1)):
        data = bytearray(1900)
        data[92], data[102], data[104], data[105], data[440] = 18, phase, action, delay, pending
        data[626:632] = b"ABCDEF"
        pack_into("<H", data, 218, timeout)
        events = tick(data)
        if phase == 0 and delay == 1 and action == 2:
            require(("page", b"FEDCBA", 1000) in events, "Vendor page in controller byte order")

    # A link event can replace the peer while the task prepares the
    # reverse-order page address. The first pair is read before byte zero
    # is stored. The remaining four are read before byte two is stored.
    for index in range(6):
        data = bytearray(1900)
        data[92], data[104], data[105] = 18, 2, 1
        data[626:632] = b"ABCDEF"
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
            data = bytearray(1900)
            data[43], data[53], data[54], data[55] = profile, 1, 50, reverse
            data[516] = charging
            pack_into("<I", data, 328, linked << 13)
            for cpu in pair.both:
                cpu.indicator_edges = []
            tick(data)
            falling = linked and not charging and profile < 16
            expected = [(0, 1 - reverse)] if reverse == falling else []
            for cpu in pair.both:
                require(cpu.indicator_edges == expected, f"Indicator edge {expected}")
                require(cpu.read(CONTROLLER + 54, "2B") == (0, 1 - reverse), "Indicator phase")
                cpu.indicator_edges = None

    # A searching Switch pad advances when the timer exceeds its period.
    # The shifted mask is visible before the correction at each end.
    data = bytearray(1900)
    data[50], data[92], data[107] = 1, 18, 1
    for cpu in pair.both:
        cpu.indicator_cycle = [(1, 0)]
    for mask, reverse in ((2, 0), (4, 0), (8, 0), (4, 1), (2, 1), (1, 1), (2, 0)):
        tick(data)
        held = pair.factory.load(CONTROLLER, len(data))
        require((held[50], held[54], held[55]) == (data[50], 1, data[55]), "Hold on period")
        tick(held)
        data = pair.factory.load(CONTROLLER, len(data))
        require((data[50], data[54], data[55]) == (mask, 0, reverse), "Advance on next tick")
    for cpu in pair.both:
        require(cpu.indicator_cycle == [(1, 0), (2, 0), (4, 0), (8, 0), (16, 0), (4, 0), (4, 1),
                                        (2, 1), (1, 1), (0, 1), (2, 1), (2, 0)],
                "Switch indicator reversals")
        cpu.indicator_cycle = None

    def sample(data, offset, marker, change, *, clock=(51, "B", 1), fmt="B"):
        for cpu in pair.both:
            cpu.armed = False
            cpu.sample_at = clock
            cpu.after_sample = offset, fmt, marker, change
        events = tick(data)
        require(all(cpu.after_sample is None for cpu in pair.both), f"Shared sample at {offset}")
        return events

    # Wake mode still samples the indicator byte. A mode change at that
    # read affects the reconnect timer but comes too late for this blink.
    for mode in (7, 0x107):
        data = bytearray(1900)
        data[56] = 9
        pack_into("<I", data, 500, mode)
        pack_into("<H", data, 158, 20)
        sample(data, 536, 0xa4, lambda cpu: cpu.write(CONTROLLER + 500, "I", 2))
        require(pair.factory.read(CONTROLLER + 158, "H") == (1,), "Idle reconnect timer")
        phase = (1, 0) if mode == 7 else (0, 1)
        require(pair.factory.read(CONTROLLER + 54, "BB") == phase, "Retained wake mode")

    # Idle samples both charge fields even with the charger unplugged
    # and before the first blink. Debounce observes the newer connection.
    for charging, elapsed in itertools.product((0, 1), (0, 49, 50)):
        data = bytearray(1900)
        data[52], data[54], data[516] = 4, elapsed, charging
        pack_into("<I", data, 500, 2)
        sample(data, 53, 0xb7, lambda cpu: cpu.write(CONTROLLER + 516, "B", 1 - charging))
        expected = (4, 0) if charging else (3, 0xb7)
        require(pair.factory.read(CONTROLLER + 52, "2B") == expected, "Charge debounce")
        require(pair.factory.read(CONTROLLER + 55, "B") == (charging and elapsed == 50,),
                "Retained charge state")

    # The radio can arm a new delay when the disconnect bit is sampled.
    # The sample occurs on every countdown tick, including the last one.
    for remaining in (1, 2, 3, 255, 65535):
        data = bytearray(1900)
        data[92], data[102] = 18, 3
        pack_into("<H", data, 218, remaining)
        sample(data, 440, 0xd9, lambda cpu: cpu.write(CONTROLLER + 105, "B", 4))
        require(pair.factory.read(CONTROLLER + 105, "B") == (3,), "New retry delay")
        require(pair.factory.read(CONTROLLER + 218, "H") == (remaining - 1,), "Retry count")

    for linked, charging, pending, level, fast in itertools.product(
            (0, 1), (0, 1), (0, 2, 4, 7), (0, 1, 2, 3, 4), (0, 1)):
        for n in range(10):
            data = bytearray(rng.randbytes(1900))
            data[352] = data[96] = data[536] = 0
            data[92] = rng.choice((15, 18, 19, 20))
            data[22], data[516] = level, charging
            data[43] = rng.choice((3, 15, 16))
            data[50:57] = bytes((1 << (n % 4), n, n, n % 3, rng.choice((0, 25, 50, 255)), n % 2, 9))
            data[107] = 25
            data[99], data[440], data[512] = 0, 0, fast
            pack_into("<I", data, 328, linked << 13)
            pack_into("<I", data, 500, pending)
            pack_into("<H", data, 158, rng.choice((0, 99, 599, 600, 699, 65535)))
            events = tick(data, pin=(n % 2) << 8)
            require(events[-3:] == [("gamepad",), ("render",), again], "Tick order")

    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("bluetooth_disconnect", 0x1E01D38),
                 lambda *_, cpu=cpu: cpu.interrupt_retry("disconnect", 1, 37, 3))
        cpu.hook(cpu.symbols.get("bluetooth_connect", 0x1E04A2E),
                 lambda *_, cpu=cpu: cpu.interrupt_retry("connect", 3, 37, 3))
    for previous, requested in itertools.product((0, 98, 99, 100, 199, 499, 599, 600, 699, 65535),
                                                 (0, 1, 2, 255)):
        data = bytearray(1900)
        data[56], data[512] = 9, requested
        pack_into("<H", data, 158, previous)
        pack_into("<I", data, 500, 4)
        elapsed = (previous + 1) & 65535
        for cpu in pair.both:
            cpu.reconnect_target = elapsed
            cpu.reconnect_steps = 0
        events = tick(data)
        a, b = pair.both
        require(a.reconnect_target is b.reconnect_target is None and
                a.reconnect_steps == b.reconnect_steps > 0,
                f"Gamepad dispatch after reconnect tick {elapsed} with request {requested}")
        expected = bool(requested) and elapsed <= 600 and elapsed % 100 == 0
        require(any(event[0] == "connect" for event in events) == expected, "Reconnect window")

    for requested in (0, 1, 2, 255):
        data = bytearray(1900)
        data[56], data[512] = 9, requested
        pack_into("<H", data, 158, 299)
        pack_into("<I", data, 500, 4)
        for cpu in pair.both:
            cpu.service_started = False
            cpu.service_change = not requested
        events = tick(data)
        require(all(cpu.service_change is None for cpu in pair.both), "Reconnect interval")
        require(any(event[0] == "connect" for event in events) == bool(requested),
                "Service request sampled before checking the reconnect interval")

    reconnect = (158, "H", 100)

    def reconnect_due():
        data = bytearray(1900)
        data[56], data[512] = 9, 1
        pack_into("<H", data, 158, 99)
        pack_into("<I", data, 500, 4)
        return data

    def clear_peer(cpu):
        cpu.write(CONTROLLER + 440, "B", 0)
        cpu.write(CONTROLLER + 99, "B", 0)

    # A pending disconnect still samples the peer byte. Clearing both
    # at that point leaves the new request armed and restarts the window.
    for disconnect in (0, 1, 2, 0x80):
        data = reconnect_due()
        data[440], data[512] = disconnect, 0
        sample(data, 99, 0xb7, clear_peer, clock=reconnect)
        require(pair.factory.read(CONTROLLER + 158, "H") == (0,) and
                pair.factory.read(CONTROLLER + 512, "B") == (1,), "Restart the reconnect window")

    # The flags and mode are separate samples. Entering Flashplay between
    # them blocks the connection. Returning to Switch mode permits the
    # call unless paging was active at the first sample.
    for paging, (previous, mode) in itertools.product((0, 1), ((18, 20), (20, 18))):
        data = reconnect_due()
        data[92] = previous
        flags = (1 << 13) | (paging << 19)
        events = sample(data, 328, flags, lambda cpu: cpu.write(CONTROLLER + 92, "B", mode),
                        clock=reconnect, fmt="I")
        require(any(event[0] == "connect" for event in events) == (not paging and mode == 18),
                "Mode sampled after the page flag")

    data = reconnect_due()
    pack_into("<I", data, 328, 1 << 19)
    events = sample(data, 92, 18, lambda cpu: cpu.write(CONTROLLER + 328, "I", 0), clock=reconnect)
    require(not any(event[0] == "connect" for event in events), "Keep the sampled page flag")

    for phase, pending in itertools.product((3, 2, 1), (0, 1, 2)):
        data = bytearray(1900)
        data[92], data[102], data[440] = 18, phase, pending
        pack_into("<H", data, 218, 1)
        events = tick(data)
        if phase == 3 and pending & 1:
            require(events == [("delay", 1), ("gamepad",), ("render",), again], "Pending disconnect")
            continue
        name = "connect" if phase == 2 else "disconnect"
        require(events[1] == (name, phase, 0), "Expired retry timer at radio call")
        if phase == 2:
            require(pair.factory.read(CONTROLLER + 218, "H") == (0,), "Page timeout cleared again")
        else:
            action = 2 if phase == 1 else 1
            require(pair.factory.read(CONTROLLER + 104, "BB") == (action, 39), "Next retry phase")

    for phase, replacement in itertools.product((1, 3), (0, 1, 10)):
        data = bytearray(1900)
        data[92], data[102] = 18, phase
        pack_into("<H", data, 218, 1)
        for cpu in pair.both:
            cpu.retry_interrupt = replacement
        events = tick(data)
        armed_phase, action = (0, 2) if phase == 1 else (1, 1)
        require(("armed", armed_phase, action, 40) in events, "Retry state before first tick")
        require(pair.factory.read(CONTROLLER + 102, "BxBB") == (0, action, 39),
                "First tick consumes the armed duration")

    for cpu in pair.both:
        cpu.motion = cpu.symbols.get("motion_push", 0x1E0499E)
        cpu.cpu.add_breakpoint(cpu.motion)
    for linked, reverse, mask in itertools.product((0, 1), (0, 1), (16, 32, 255)):
        data = bytearray(1900)
        data[43], data[54], data[55] = mask, 25, reverse
        pack_into("<I", data, 500, 2)
        pack_into("<I", data, 328, (1 - linked) << 13)
        tick(data, linked=linked)
        require(pair.factory.read(CONTROLLER + 55, "B") == (reverse ^ linked,),
                "Indicator follows updated link")

    for reverse, period in itertools.product((0, 1), (0, 25, 26, 255)):
        data = bytearray(1900)
        data[54], data[55], data[107] = 25, reverse, period
        pack_into("<I", data, 500, 2)
        tick(data, linked=1, before_idle=True)
        require(pair.factory.read(CONTROLLER + 55, "B") == (reverse ^ (period < 26),),
                "Link change before idle indication")

    # Count PI32 instructions from the indicator time write. A link
    # notification between the two peer samples skips the idle return
    # and advances the Switch mask. Before both it takes the linked
    # blink path, and after both it leaves the idle timer running.
    linked = (1, 0, 1)
    searching = (2, 0, 0)
    idle = (1, 26, 0)
    for delay, phase in enumerate((linked, searching, searching, searching, idle), start=5):
        data = bytearray(1900)
        data[43], data[50], data[92] = 16, 1, 18
        data[54] = data[107] = 25
        pack_into("<I", data, 500, 2)
        for cpu in pair.both:
            cpu.link_delay = delay
        tick(data, linked=1)
        require(pair.factory.read(CONTROLLER + 50, "B3xBB") == phase,
                f"Switch indicator after link notification at step {delay}")
    return pair.results()
