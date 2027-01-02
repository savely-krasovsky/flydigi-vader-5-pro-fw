"""Compare timed sleeps, early wakes, veto paths and board pin operations."""

import itertools
import random
from collections import Counter

from addresses import at, field, image, reference_image, size
from board import BOARD, CONTROLLER, POWER_CONTROL, controller
from context import ELAPSED, JIFFIES, TASK_ENTRY, TIMER
from flash import ROUTE, SFC, Flash
from idle import IDLE_HANDLE, Startup
from kernel import DEADLINE, DEPTH, LOCK_DEPTH, RUNNING, SCHEDULER, SCHEDULER_WINDOWS, TICKS
from machine import require
from p33 import MASK, READ, SET, WRITE
from power_cycle import BOARD_CALLBACKS, PowerCycle, ShutdownHardware, SupplyOff
from sdk.soundbox import POWER as POWER_FIELDS
from sleep import IRQ_SYSTEM, PMU_CONTROL, POWER, USB_IDLE
from test_diff_usb import UsbPair
from timers import TIMER_RAM
from usb import COMMAND, CONTROL, IO, check_usb_inputs
from wakeup import PIN_TABLE, WAKE_WINDOWS, bind_charger_wake, bind_wake_profiles, check_board_wake

PAUSED = at("tick_paused")
SLEEP = at("sleep_cycles")
# The power settings end where the callbacks of the board begin.
SETTINGS = (POWER, field("PowerState.enter"))
PINS = (PIN_TABLE, size("wake_pins"))
CONTROL_STATE = (CONTROLLER, field("Controller.mode_flags"))
PA_INPUT = 0x1E5004
PA15 = 1 << 15


def test_power_cycle(elf, app):
    # The SI sleep code and the Soundbox driver share one power control block.
    for local, sdk in POWER_FIELDS.items():
        require(reference_image().field("PowerState." + local) == image(elf).field("power_hdl." + sdk),
                f"BR23 power field {local}")

    windows = (*SCHEDULER_WINDOWS, *TIMER_RAM, SETTINGS,
               (CONTROLLER, field("Controller.usb")), (controller("input_timer"), 8),
               (SLEEP, 9), (JIFFIES, 4), (ELAPSED, 4))
    pair = UsbPair(elf, app, windows, PowerCycle)
    bind_charger_wake(pair)
    for device in pair.both:
        device.prepare_sleep()
    pair.check("power clients")

    rng = random.Random(0x1E2E720)
    for stage in (0, 1, 2, 255):
        registers = {port + reg: rng.getrandbits(32) for port in range(0x1E5000, 0x1E5100, 64)
                     for reg in (0, 8, 12, 16, 20)}
        for device in pair.both:
            device.regs.update(registers)
        pair.call("board_sleep_enter", stage)
        pair.call("board_sleep_exit", 31)

    for paused, enabled, idle in itertools.product(range(2), repeat=3):
        for device in pair.both:
            device.write(PAUSED, "B", paused)
            device.write(at("power", "duration"), "I", 1234)
            device.write(at("power", "flags"), "B", enabled * 4)
            device.write(USB_IDLE, "I", idle)
        pair.call("power_sleep", budget=50000)
        if paused or not (enabled and idle):
            expected = 1234 if paused else 0
            require(pair.factory.read(at("power", "duration"), "I") == (expected,), "Sleep veto")

    for i, (flags, timeout, wake) in enumerate(itertools.product((0, 2, 4, 6), (0, 30, None),
                                                                (0, 2, 8, 64))):
        for device in pair.both:
            device.write(PAUSED, "B", 0)
            device.write(USB_IDLE, "I", 1)
            device.write(at("power", "mode"), "B", 1 if i % 2 else 3)
            device.write(at("power", "source"), "B", i % 3)
            device.write(controller("rc_enabled"), "B", i % 2)
            device.write(TICKS, "I", 0)
            device.write(SCHEDULER, "I", 1 if timeout is None else 2)
            device.write(DEADLINE, "I", timeout or 0)
            device.p33.regs.update({9: 0xA0 | i % 16, 0x35: flags, 0x93: 4, 0xA8: wake,
                                    0x44: 0, 0x45: 0, 0x46: 32, 0x47: 0})
            device.status = iter([32, 128])

        for device in pair.both:
            device.call("power_sleep", budget=50000)
            flash = [value & 1 for reg, value in device.writes if reg == SFC]
            require(flash == ([] if timeout == 0 else [0, 1]),
                    f"Unexpected SFC transition {i=} {timeout=} {flash=}")
        pair.check("power_sleep")
        # Charger notifications may arm a 2 ms timer. Remove it before
        # testing the next veto.
        for device in pair.both:
            if wake in (8, 64):
                for slot in (controller("input_timer"), controller("full_timer")):
                    timer, = device.read(slot, "I")
                    if timer:
                        device.call("usr_timer_del", timer)
                        device.write(slot, "I", 0)
                device.call("timer_high_dispatch")
    pair.check("wake timer cleanup")
    return pair.results()


class SleepEntry(PowerCycle):
    """Model expiry during a timer read and the PMU's two restart flags."""

    class Restart(Exception):
        pass

    expire_client = watch_reset = False

    def expect_restart(self, name):
        self.watch_reset = True
        try:
            self.call(name, budget=50000)
        except self.Restart:
            return
        raise AssertionError(f"Expected a restart request during {name}")

    def p33_access(self, op, address, value):
        if self.expire_client and op == READ and address == 0x47:
            # The last byte of the client period has already been latched.
            self.p33.regs[0x35] &= ~2
        if self.watch_reset and op == WRITE and address == 0xA0 and value & 16:
            raise self.Restart
        super().p33_access(op, address, value)

    def run(self, count):
        # Keep the instruction trace up to the PMU write that ends execution.
        return super().run(1 if self.watch_reset else count)


def test_sleep_entry(elf, app):
    windows = (*SCHEDULER_WINDOWS, SETTINGS, (SLEEP, 9), (JIFFIES, 4))
    counts, reached = Counter(), set()
    # The fixture programs an 8192-cycle client period and a 129-cycle minimum.
    for remaining, expire in ((128, False), (129, False), (130, False), (130, True)):
        pair = UsbPair(elf, app, windows, SleepEntry)
        for device in pair.both:
            device.prepare_sleep()
            device.p33.regs[0x35] = 2
            device.p33.counters[2] = 8192 - remaining
            device.expire_client = expire
            device.writes.clear()
            device.call("power_sleep", budget=50000)
            slept = remaining > 129 and not expire
            transitions = [v & 1 for address, v in device.writes if address == SFC]
            require(transitions == ([0, 1] if slept else []), "Client deadline at sleep entry")
            require(device.read(TICKS, "I") == (29 if slept else 0,), "Ticks after client vote")
        pair.check("client timer veto")
        calls, seen = pair.results()
        counts.update(calls)
        reached.update(seen)

    for flags in (0x40, 0x80, 0xC0):
        pair = UsbPair(elf, app, windows, SleepEntry)
        for device in pair.both:
            device.prepare_sleep()
            device.regs[PMU_CONTROL] |= flags
            device.expect_restart("power_sleep")
            require(device.read(at("power", "reset_on_wake"), "B") == (1,), "Latched PMU restart")
            require(device.regs[SFC] & 1 and device.regs[0x1E5000] & 64, "Flash and PA6 restored")
            require(device.read(PAUSED, "B") == (1,) and device.read(TICKS, "I") == (0,),
                    "Restart before the scheduler resumes")
        pair.check("PMU restart after standby")
        calls, seen = pair.results()
        counts.update(calls)
        reached.update(seen)
    # Before the first RC sample, calibration requests a restart
    # without replacing either the measured frequency or the active rate.
    pair = UsbPair(elf, app, (*windows, (controller("rc_enabled"), 24)), SleepEntry)
    for device in pair.both:
        device.write(controller("rc_enabled"), "B3xB3xB3xII", 1, 0, 1, 0, 32000)
        device.write(at("power", "frequency"), "I", 32768)
        device.expect_restart("rc_calibrate")
        require(device.read(controller("rc_frequency"), "I") == (32000,) and
                device.read(at("power", "frequency"), "I") == (32768,), "Awaiting first RC sample")
    pair.check("RC restart before measurement")
    calls, seen = pair.results()
    return counts + calls, reached | seen


class PinSleep(PowerCycle):
    """Pulse PA15 while the PMU is busy, using the board's channel 1 setup."""

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.acks = []
        self.timer_writes = []
        self.expire_on_ack = False

    def p33_access(self, op, address, value):
        super().p33_access(op, address, value)
        regs = self.p33.regs
        if op == WRITE and address == 0x34 and value == 1:
            require(not self.regs[SFC] & 1, "Standby with flash suspended")
            require(regs[0xC1] & 63 == 15 and regs[0x90] & 2, "PA15 wake routing")
            regs[0x35] = 1
            self.samples = 0
        elif op == READ and address == 0x35 and regs.get(0x35, 0) & 1:
            # Press on the first PMU poll. On the next, either release
            # the button or hold it until the programmed timeout.
            self.samples += 1
            high = self.samples == 2 and self.release is not None
            previous = bool(self.regs[PA_INPUT] & PA15)
            self.regs[PA_INPUT] = (self.regs[PA_INPUT] & ~PA15) | (PA15 if high else 0)
            if high != previous and previous == bool(regs[0x91] & 2):
                regs[0xA8], regs[0x93] = 2, 2
                self.p33.counters[4] = self.release if high else 0
                regs[0x35] = 4
            elif self.samples == 2:
                regs[0x35] = 0
        elif op == WRITE and address == 0x92:
            regs[0x93] &= ~value
            self.acks.append(value)
            if self.expire_on_ack:
                regs[0x35] &= ~4
        elif address == 0x59 and op != READ and self.acks:
            self.timer_writes.append((op, value))

    def mmio(self, address, width, write, value):
        if write and address == 0x1E5000 and value & 64:
            require(self.regs[SFC] & 1, "Restore flash before PA6")
            self.board_duration, = self.read(at("power", "duration"), "I")
        return super().mmio(address, width, write, value)


def test_wake_time(elf, app):
    windows = (*SCHEDULER_WINDOWS, SETTINGS, PINS, (SLEEP, 9), (JIFFIES, 4))
    counts, reached = Counter(), set()
    # A 30-tick sleep lasts exactly 300 ms at 16 and 32 kHz. The
    # 32768 Hz crystal loses 13 us when rounding to whole cycles.
    # Use adjacent counts across its one- and ten-tick boundaries.
    cases = [(16000, 160), (16000, None), (32000, 320), (32000, None),
             (32768, 327), (32768, 328), (32768, 3276), (32768, 3277), (32768, None)]
    # At 32 kHz let PA15 rise one cycle before the deadline. The timer
    # may finish while the driver acknowledges the GPIO interrupt.
    trials = [(hz, release, False) for hz, release in cases]
    trials.extend([(32000, 9599, False), (32000, 9599, True)])
    for hz, release, expire_on_ack in trials:
        pair = UsbPair(elf, app, windows, PinSleep)
        for device in pair.both:
            device.release = release
            device.expire_on_ack = expire_on_ack
            device.prepare_sleep()
            device.regs[PA_INPUT] = PA15
        pair.call("sleep_clock_set", hz)
        pair.call("power_sleep", budget=50000)
        period = 30 * hz // 100
        # The PMU starts recovery 20 cycles plus three stabilization
        # delays before expiry. These sum to 1+16+1 or 1+32+4 cycles.
        wake = period - 20 - (18 if hz == 16000 else 37)
        early = release is not None and not expire_on_ack
        usec = (release if early else period) * 1000000 // hz
        ticks = usec // 10000
        for device in pair.both:
            burst = bytes(device.p33.regs[i] for i in range(0x48, 0x50))
            require(burst == wake.to_bytes(4, "big") + period.to_bytes(4, "big"),
                    "Wake and period programmed from the active oscillator")
            wake_acks = [2] if release is not None else []
            require(device.samples == 2 and device.acks == wake_acks,
                    "Only releasing PA15 should trigger a wake acknowledgement")
            stop = [(MASK, 0xFE), (SET, 0x40), (SET, 0x10)]
            require(device.timer_writes == (stop if early else []), "Cancel only a running timer")
            require(device.board_duration == period * 1000000 // hz,
                    "PA6 restored before adjusting the planned duration")
            require(device.read(at("power", "duration"), "I") == (usec,), "Actual sleep duration")
            require(device.read(TICKS, "I") == (ticks,) and
                    device.read(JIFFIES, "I") == (10 + ticks,), "Scheduler elapsed ticks")
            # The firmware multiplies by the 96 MHz clock in 32 bits.
            cycles = (96000000 * usec & 0xFFFFFFFF) // 1000000
            require(device.regs[TIMER + 4] == cycles, "Wrapped tick counter adjustment")
        calls, seen = pair.results()
        counts.update(calls)
        reached.update(seen)
    return counts, reached


class ScheduledSleep(PinSleep, Startup):
    """Latch a PMU period IRQ during standby and drop the line on acknowledgement."""

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.period_acks = []

    def p33_access(self, op, address, value):
        regs = self.p33.regs
        busy = regs.get(0x35, 0) & 1
        super().p33_access(op, address, value)
        if op == READ and address == 0x35 and busy and not regs[0x35]:
            require(not self.regs[SFC] & 1 and self.read(LOCK_DEPTH, "I")[0], "Masked expiry")
            self.expiry = self.cpu.get_reg("irq_entries")
            regs[0x59] |= 0xA0
            self.cpu.irq_line(IRQ_SYSTEM, 1)
        elif op == SET and address == 0x59 and regs[0x59] & 0xA0:
            require(self.regs[SFC] & 1 and self.read(DEPTH, "I") == (0,) and
                    self.cpu.get_reg("irq_entries") == self.expiry + 1, "IRQ after resume")
            self.period_acks.append(value)
            regs[0x59] &= ~(value << 1)
            if not regs[0x59] & 0xA0:
                self.cpu.irq_line(IRQ_SYSTEM, 0)


def test_scheduled(elf, app):
    windows = (*SCHEDULER_WINDOWS, (POWER, size("PowerState")), PINS, (SLEEP, 9),
               (JIFFIES, 4), (ELAPSED, 4))
    counts, reached = Counter(), set()
    # The idle task advances time during sleep. Only a real tick unblocks
    # sys_event, including when sleep reached its deadline exactly.
    for hz, delay, release, timeline in (
            (32768, 2, None, (1, 2)),
            (32768, 3, None, (2, 3)),
            (32768, 30, None, (29, 30)),
            (32000, 30, None, (30, 31)),
            (32768, 30, 328, (2, 29, 30))):
        pair = UsbPair(elf, app, windows, ScheduledSleep)
        for offset, name in BOARD_CALLBACKS:
            pair.bind_pointer(POWER + offset, name)
        for device in pair.both:
            device.release = release
            device.start_timers()
            device.board_setup()
            device.enable_sleep()
            device.regs[PA_INPUT] = PA15
            device.call("sleep_clock_set", hz)
            device.start_task(b"sys_event")
            require(device.invoke("os_time_dly", delay, allow_idle=True) is None,
                    "Event delay should leave the idle task running")
            require(device.read(DEADLINE, "I") == (delay,), "Event deadline")
        pair.check("scheduled sleep entry")
        for pulse, now in enumerate(timeline, 1):
            done = pulse == len(timeline)
            sleep = not done and delay > 2
            early = pulse == 1 and release is not None
            for device in pair.both:
                device.period_acks.clear()
                current = device.tick(allow_idle=True)
                require(current == (device.entries[TASK_ENTRY] if done else None),
                        "Event task resume")
                require(device.read(TICKS, "I") == (now,) and
                        device.read(JIFFIES, "I") == (10 + now,) and
                        device.read(ELAPSED, "I") == (pulse,), "Scheduled tick accounting")
                if not done:
                    require(device.read(RUNNING, "I") == device.read(IDLE_HANDLE, "I"),
                            "Idle task while waiting for next tick")
                states = [value & 1 for reg, value in device.writes if reg == SFC]
                require(states == ([0, 1] if sleep else []), "Standby interval")
                require(device.period_acks == ([0x40, 0x10] if sleep and not early else []),
                        "Deferred period and wake acknowledgements")
                require(device.acks == ([2] if early else []), "PA15 acknowledgement")
                if early:
                    device.acks.clear()
                    device.release = None
                    device.p33.regs[0xA8] = 0
            pair.check("scheduled sleep tick")
        calls, seen = pair.results()
        counts.update(calls)
        reached.update(seen)
    return counts, reached


def test_off(elf, app):
    pair = UsbPair(elf, app)
    rng = random.Random(0x1E03CFE)
    for pin in (0, 1, 2, 255):
        for prior, setting in itertools.product((0, 0x55, 0xAA, 0xFF), (0, 1)):
            for device in pair.both:
                device.p33.regs.update({0x8098: prior, 0x809B: prior, 0x809C: prior})
                device.p33.accesses.clear()
            pair.call("rtc_port_pr_pu", pin, setting)
            pair.call("rtc_port_pr_die", pin, setting)
            pair.call("rtc_port_pr_read", pin, result=True)
            require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "RTC access order")
            mask = 1 << pin if pin < 2 else 0
            expected = prior | mask if setting else prior & ~mask
            for reg in (0x809B, 0x809C):
                require(pair.factory.p33.regs[reg] == expected, "RTC trigger pin mask")
            require(bool(pair.factory.p33.accesses) == (pin < 2), "RTC transactions")
        pair.call("rtc_port_pr_pd", pin, 0)
        pair.call("rtc_port_pr_in", pin)
    for _ in range(32):
        registers = {port + reg: rng.getrandbits(32) for port in range(0x1E5000, 0x1E5100, 64)
                     for reg in (0, 8, 12, 16, 20)}
        registers.update({CONTROL: rng.getrandbits(32), IO: rng.getrandbits(16)})
        port = {addr: rng.getrandbits(8) for addr in range(0x8099, 0x809E)}
        for device in pair.both:
            device.regs.update(registers)
            device.p33.regs.update(port)
        pair.call("board_power_off")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "RTC shutdown order")
        for device in pair.both:
            check_usb_inputs(device, registers[IO], registers[CONTROL], dp_pullup=True)
    return pair.results()


def test_settings(elf, app):
    windows = (SETTINGS, (CONTROLLER, field("Controller.channel_service")), (BOARD, 4),
               *WAKE_WINDOWS, (at("active_wake"), 4))
    pair = UsbPair(elf, app, windows, PowerCycle)
    bind_wake_profiles(pair)
    rng = random.Random(0x1E03092)
    for signature, slot, wake, reset, pin in itertools.product((0, 85), (0, 1, 8, 9, 255),
                                                               (198, 255), (2, 3, 6, 7), (57, 58)):
        record = bytearray(rng.randbytes(24))
        record[0], record[2], record[5] = signature, slot, wake
        for device in pair.both:
            device.store(BOARD, b"\xaa" * 4)
            device.write(at("power", "off_mode"), "B", 0xFF)
            device.p33.regs.update({0x94: reset, 0xC0: pin})
            device.board_setup(record)
            check_board_wake(device, signature and wake == 198)
            require(device.events == [("read", 123, 24)], "Settings key")
            require(device.read(BOARD, "B") == (slot if signature and slot <= 8 else 0,), "Slot")
            require(device.read(controller("rumble.profile"), "B") == (184,),
                    "Forced motor profile")
        pair.check("board_power_setup")
    return pair.results()


def test_shutdown(elf, app):
    pair = UsbPair(elf, app, (SETTINGS, CONTROL_STATE, *WAKE_WINDOWS), PowerCycle)
    for cpu in pair.both:
        def delay(ticks, *_, cpu=cpu):
            require(cpu.read(controller("stopping"), "B") == (1,), "Stop latch before delay")
            require(not cpu.p33.accesses, "RTC trigger before delay")
            cpu.events.append(("delay", ticks))

        cpu.hook("os_time_dly", delay)
        cpu.p33.regs.update({addr: 255 for addr in range(0x8099, 0x809E)})
    pair.call("shutdown_signal")
    require(pair.factory.events == [("delay", 1)], "Stop tick before trigger")
    require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "RTC trigger access order")
    pair.call("usb_disable")
    require(all(pair.factory.regs[addr] == 0 for addr in (CONTROL, COMMAND, IO, IO+4)), "USB off")
    for installed, variant, source in itertools.product((False, True), (198, 255), (0, 2, 64)):
        for cpu in pair.both:
            cpu.write(LOCK_DEPTH, "I", 0)
            cpu.cpu.set_reg("icfg", 0x300)
            cpu.board_setup(bytes([85, 0, 0, 0, 0, variant])+bytes(18))
            if not installed:
                cpu.write(at("power", "power_off"), "I", 0)
            cpu.p33.regs.update({0xA8: source, 0x93: 4})
        pair.call("shutdown_prepare", result=True, budget=50000)
        for cpu in pair.both:
            check_board_wake(cpu, variant == 198)
        require(pair.factory.read(LOCK_DEPTH, "I") == (1,), "Remain in critical section")
    return pair.results()


def test_power_down(elf, app):
    class RetryAtFlash(Exception):
        pass

    class Shutdown(ShutdownHardware, PowerCycle):
        def __init__(self, **options):
            super().__init__(**options)
            self.shutdown_ports()

        def run(self, count):
            # No cache model. Stop before the retry enters flash with SFC off.
            pc = self.cpu.pc & 0x1FFFFFF
            if self.requests and pc == self.symbols["board_disconnect_usb"]:
                raise RetryAtFlash
            return super().run(1 if self.delayed else count)

    pair = UsbPair(elf, app, (SETTINGS, CONTROL_STATE, (at("off_attempts"), 1)), Shutdown)
    cases = itertools.product((0, 1, 9, 11, 41, 43), (0, 1), (False,))
    for adapter, route, delayed in itertools.chain(cases, ((0, 0, True), (0, 1, True))):
        for cpu in pair.both:
            cpu.requests = 0
            cpu.delayed = delayed
            cpu.regs.update({SFC: 1, ROUTE: route << 16, POWER_CONTROL: 0})
            cpu.board_setup()
            cpu.p33.regs[0xA1] = adapter
            cpu.p33.regs[0xA0] = 0
            try:
                cpu.call("shutdown_power_off", budget=50000)
            except SupplyOff:
                require(not delayed, "Unexpected supply loss")
            except RetryAtFlash:
                require(delayed, "Unexpected shutdown retry")
            else:
                raise AssertionError("Expected PMU power-off")
            require(cpu.requests == 1 and cpu.read(at("off_attempts"), "B") == (int(delayed),),
                    "Count a retry only if the supply stays on")
            clears = [("clear", 0x1E1900, 244)] * (1 + delayed)
            require(cpu.events == clears and not cpu.regs[SFC] & 1, "Analog and flash shutdown")
            require(bool(cpu.p33.regs[0xA0] & 16) == (adapter in (11, 41)), "5 V edge check")
        pair.check("shutdown_power_off")
    counts, reached = pair.results()

    class ResetRequested(Exception):
        pass

    class RetainedShutdown(Shutdown):
        """Conditional path with the previously executed USB instructions still cached."""

        def __init__(self, **options):
            super().__init__(**options)
            entry = self.symbols["board_disconnect_usb"]
            disable = self.symbols["usb_disable"]
            self.usb_code = range(entry, entry + 4), range(disable, disable + 22)
            self.delayed = True
            self.requests = 0
            self.cached = []
            self.hits = []
            self.reset_at = None

        def p33_access(self, op, address, value):
            super().p33_access(op, address, value)
            if op == SET and address == 0xA0 and value & 16:
                self.reset_at = self.requests

        def fetch_with_sfc_off(self, pc):
            require(pc in self.cached, f"Uncached instruction at {pc:#x}")
            self.hits.append(pc)

        def run(self, count):
            if self.reset_at is not None and not self.p33.frame:
                raise ResetRequested
            if self.requests:
                # Only single-step the last retry to stop on the P33 reset command.
                return Flash.run(self, 1 if self.requests >= 100 else count)
            pc = self.cpu.pc & 0x1FFFFFF
            ran = super().run(1)
            if ran and self.regs[SFC] & 1 and any(pc in span for span in self.usb_code):
                self.cached.append(pc)
            return ran

    pair = UsbPair(elf, app, (SETTINGS, CONTROL_STATE, (at("off_attempts"), 1)),
                   RetainedShutdown)
    for cpu in pair.both:
        cpu.board_setup()
        cpu.p33.regs.update({0xA1: 0, 0xA0: 0})
        try:
            cpu.call("shutdown_power_off", budget=100000)
        except ResetRequested:
            pass
        else:
            raise AssertionError("Expected the shutdown retry limit")
        require(cpu.reset_at == 101 and cpu.read(at("off_attempts"), "B") == (101,),
                "Power-off reset limit")
        require(all(code.start in cpu.cached for code in cpu.usb_code), "First USB shutdown")
        require(cpu.hits == cpu.cached * 100, "Only previously fetched USB code")
        require(cpu.events == [("clear", 0x1E1900, 244)] * 101, "Analog shutdown on every retry")
        require(cpu.p33.regs[0xA0] & 16 and not cpu.regs[SFC] & 1, "Reset after failed shutdown")

        # Delay the effect of the reset by one more PMU transaction.
        # Continue from the interrupted P33 command with flash still off.
        cpu.reset_at = None
        try:
            cpu.resume(cpu.cpu.pc, 4000)
        except ResetRequested:
            pass
        else:
            raise AssertionError("Expected a repeated reset request")
        require(cpu.reset_at == 102 and cpu.read(at("off_attempts"), "B") == (102,),
                "Second reset request")
        require(cpu.hits == cpu.cached * 101 and not cpu.regs[SFC] & 1, "Retry using retained code")
        require(cpu.events == [("clear", 0x1E1900, 244)] * 102,
                "Analog shutdown after reset request")
    pair.check("shutdown with USB code retained")
    calls, seen = pair.results()
    return counts + calls, reached | seen
