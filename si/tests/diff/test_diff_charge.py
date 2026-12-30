"""Compare charger register shadows, timed filters, device events and reports."""

import itertools
import random

from addresses import at
from board import CONTROLLER, controller
from charger_start import BOARD_CHARGER, ONLINE, ChargerStart
from charging import (CONFIG, Charging, DETECT, FULL_TIMER, INPUT_POWER, INPUT_TIMER,
                      LDO5V, LVCMP, SOURCE, poll_charge)
from events import prepare_events
from kernel import LOCK_DEPTH
from machine import require
from test_diff_memory import MemoryPair
from timers import TIMER_RAM
from wakeup import PIN_TABLE, WAKE_WINDOWS, bind_charger_wake


CONTROL = ((at("chg_con0"), 1), (at("wake_mask"), 1))
ANA_KEEP, KEEP_PDIO = 0x16, 1 << 6
PWR_NO_CHANGE, PWR_LDO33 = 0, 1
FALLING = 1 << 1


class ChargePair(MemoryPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*TIMER_RAM, *CONTROL, (CONTROLLER, 1000)),
                         Charging)
        bind_charger_wake(self)
        for device in self.both:
            device.prepare()

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.p33.regs == b.p33.regs, f"{name}: P33")
        require(a.p33.accesses == b.p33.accesses, f"{name}: SPI")
        require(a.events == b.events, f"{name}: device events")
        for device in self.both:
            device.p33.accesses.clear()

    def poll(self, name):
        for device in self.both:
            device.poll()
        self.check(name)


def test_charge(elf, app):
    pair = ChargePair(elf, app)
    for addr, shift in itertools.product(range(23, 30), range(8)):
        pair.call("chg_reg_set", addr, shift, 8 - shift, 0xED)
    # Seed the shadow and the hardware with complementary values.
    # Untouched bits must come from the shadow even on a narrow update.
    for addr, shadow in ((24, controller("charger_wakeup")), (26, at("chg_con0")),
                         (27, controller("charger_control1")),
                         (28, controller("charger_control2"))):
        for shift in range(8):
            for width in range(1, 9-shift):
                for cpu in pair.both:
                    cpu.write(shadow, "B", 0xA5)
                    cpu.p33.regs[addr] = 0x5A
                pair.call("chg_reg_set", addr, shift, width, 0xD3)
                mask = ((1 << width) - 1) << shift
                expected = (0xA5 & ~mask) | ((0xD3 << shift) & mask)
                require(pair.factory.read(shadow, "B") == (expected,), "Charger register shadow")
                require(pair.factory.p33.regs[addr] == expected, "Charger register transfer")
    for off_filter in (0, 3):
        for device in pair.both:
            device.prepare(off_filter)
        for comparator, supply in ((1, 1), (1, 0), (0, 1), (0, 0), (1, 1), (0, 0)):
            for device in pair.both:
                device.p33.regs.update({LDO5V: supply * DETECT, LVCMP: comparator * DETECT})
            pair.call("sub_wakeup_isr")
            pair.call("sub_wakeup_isr")
            polls = 51 if comparator or supply else 11 + off_filter
            for _ in range(polls):
                pair.poll("input filter")
            require(pair.factory.read(INPUT_POWER, "B") == (comparator,), "Input power")
            pair.poll("input timer cleanup")
            for flags, state in itertools.product((0, 128), (0, 1)):
                left, right = (device.link(flags, state) for device in pair.both)
                require(left == right, "Main link")
                require(left == (1 if comparator and not state else 2 if flags else 0),
                        "Unexpected link precedence")
                pair.check("comparator to Main")
    for source, voltage in ((0, 1), (1, 0), (1, 1)):
        for device in pair.both:
            device.p33.regs.update({SOURCE: source * 64, LVCMP: voltage * DETECT})
        pair.call("charge_wakeup_isr")
        pair.call("charge_wakeup_isr")
        for _ in range(27):
            pair.poll("full filter")
    compare_cancellation(pair)
    return pair.results()


def test_comparator_dropout(elf, app):
    pair = ChargePair(elf, app)
    pair.bind_pointer(controller("charger"), BOARD_CHARGER)
    for device in pair.both:
        device.write(controller("charger"), "I", BOARD_CHARGER)
        device.p33.regs.update({LDO5V: DETECT, LVCMP: DETECT})

    def quiet(count):
        for _ in range(count):
            pair.poll("charge debounce")
            require(not pair.factory.events, "Premature charger event")

    pair.call("sub_wakeup_isr")
    quiet(50)
    pair.poll("input present")
    require(pair.factory.events == [("charge", 4), ("charge", 0)], "Input and start")
    quiet(1)  # Collect the cancelled timer.

    # Lose LVCMP on the last sample before FULL. With 5 V still detected,
    # one miss restarts the full count without clearing the input report.
    for device in pair.both:
        device.p33.regs[SOURCE] = 64
    pair.call("sub_wakeup_isr")
    pair.call("charge_wakeup_isr")
    quiet(25)
    for device in pair.both:
        device.p33.regs[LVCMP] &= ~DETECT
    quiet(1)
    require(pair.factory.read(INPUT_POWER, "B") == (1,), "Hold input power during a miss")
    for device in pair.both:
        device.p33.regs[LVCMP] |= DETECT
    quiet(25)
    pair.poll("full after comparator recovery")
    require(pair.factory.events == [("charge", 2)], "Full on the 26th consecutive sample")
    require(pair.factory.read(FULL_TIMER, "I") == (0,), "Full timer released")

    # A sustained loss eventually moves to KEEP on the same input timer.
    for device in pair.both:
        device.p33.regs[LVCMP] &= ~DETECT
    quiet(50)
    require(pair.factory.read(INPUT_POWER, "B") == (1,), "Hold input power through sample 50")
    pair.poll("input keep")
    require(pair.factory.events == [("charge", 3)], "Keep on sample 51")
    require(pair.factory.read(INPUT_POWER, "B") == (0,), "Clear input power in KEEP")

    # At CLOSE the board must already have released PDIO and returned to
    # PWR_NO_CHANGE. The LDO5V edge changes between CLOSE and OFF.
    other = 1 << 2  # An unrelated bit must survive the read-modify-write.
    pair.call("br23_set_regulator_mode", PWR_LDO33)
    pair.call("p33_or_1byte", ANA_KEEP, KEEP_PDIO | other)

    def power(device):
        mode, = device.read(at("power", "mode"), "B")
        return mode, device.p33.regs[ANA_KEEP], device.p33.regs[LDO5V] & FALLING

    posted = {cpu: [] for cpu in pair.both}
    # The board's off filter adds 100 polls before disconnect.
    for device in pair.both:
        device.observe_call("event_post", lambda *_, cpu=device: posted[cpu].append(power(cpu)))
        device.p33.regs[LDO5V] &= ~DETECT
    pair.call("sub_wakeup_isr")
    quiet(110)
    require(pair.factory.read(ONLINE, "B") == (1,), "Online through sample 110")
    for cpu in pair.both:
        require(power(cpu) == (PWR_LDO33, KEEP_PDIO | other, FALLING),
                "Retain PDIO through debounce")
    pair.poll("input removed")
    require(pair.factory.events == [("charge", 1), ("charge", 5)], "Close before off")
    for states in posted.values():
        require(states == [(PWR_NO_CHANGE, other, FALLING), (PWR_NO_CHANGE, other, 0)],
                "Power and wake edge at CLOSE and OFF")
    require(pair.factory.read(ONLINE, "B") == (0,), "Offline on sample 111")
    return pair.results()


def test_full_timer_survives_input_events(elf, app):
    # Soundbox cancels the FULL timer on both START and CLOSE. In SI an
    # in-flight confirmation can still finish after either notification.
    pair = ChargePair(elf, app)
    for device in pair.both:
        device.p33.regs[SOURCE] = 64
    for present, delay, events in ((True, 50, (4, 0)), (False, 10, (1, 5))):
        for device in pair.both:
            device.p33.regs[LVCMP] = DETECT if present else 0
        pair.call("sub_wakeup_isr")
        for _ in range(delay):
            pair.poll("input debounce")
            require(not pair.factory.events, "Early input event")
        pair.call("charge_wakeup_isr")
        handle = pair.factory.read(FULL_TIMER, "I")
        pair.poll("input transition during full confirmation")
        require(pair.factory.events == [("charge", code) for code in events], "Input event order")
        require(handle[0] and pair.factory.read(FULL_TIMER, "I") == handle, "Preserve full timer")

        # The first full sample counted only if LVCMP was high at the transition.
        for device in pair.both:
            device.p33.regs[LVCMP] = DETECT
        for _ in range(24 if present else 25):
            pair.poll("continue full confirmation")
            require(not pair.factory.events, "Early full event")
        pair.poll("full after input transition")
        require(pair.factory.events == [("charge", 2)], "Full confirmed")
        require(pair.factory.read(FULL_TIMER, "I") == (0,), "Release full timer")
        pair.poll("collect full timer")
    return pair.results()


def compare_cancellation(pair):
    # The timer service receives a 16-bit ID. The wake ISR can still see
    # the previous 32-bit handle until cancellation returns.
    def observe(device):
        def cancel(timer, *_):
            device.events.append((timer, device.read(INPUT_TIMER, "2I"),
                                  device.read(controller("off_samples"), "4H")))

        device.hook("usr_timer_del", cancel)

    for device in pair.both:
        observe(device)
        device.prepare(3)

    # Preload the last stable state to avoid posting a duplicate event.
    for voltage, supply, state in ((1, 1, 1), (1, 0, 1), (0, 0, 2), (0, 1, 4)):
        for handle in (0xFFFF0001, 0xABCD0000, 0x1234FFFF):
            for device in pair.both:
                device.events.clear()
                device.write(controller("input_state"), "B", state)
                device.write(controller("off_samples"), "4H", 13, 50, 50, 9)
                device.write(INPUT_TIMER, "2I", handle, 0)
                device.p33.regs.update({LVCMP: voltage * DETECT, LDO5V: supply * DETECT})
            pair.call("ldo5v_detect", 0)
            require(pair.factory.events == [(handle & 0xFFFF, (handle, 0), (0, 0, 0, 9))],
                    "Input debounce state at cancellation")
            require(pair.factory.read(INPUT_TIMER, "I") == (0,), "Input handle released")

    for source, retry in ((1, 0), (0, 1)):
        for device in pair.both:
            device.events.clear()
            device.write(controller("full_samples"), "H", 25)
            device.write(controller("full_retry"), "B", retry)
            device.write(FULL_TIMER, "I", 0xABCD0042)
            device.p33.regs.update({SOURCE: source * 64, LVCMP: DETECT})
        pair.call("charge_full_detect_pre", 0, budget=20000)
        require(pair.factory.events[0] == (0x42, (0, 0xABCD0042), (0, 0, 0, 0)),
                "Full debounce state at cancellation")
        require(pair.factory.read(FULL_TIMER, "I") == (0,), "Full handle released")


def test_restart_during_charge(elf, app):
    # Bring both timers to their last sample. The startup probe then sees
    # no supply, but does not discard either timer or its sample history.
    windows = (*TIMER_RAM, *CONTROL, (CONTROLLER, 1000), *WAKE_WINDOWS)
    pair = MemoryPair(elf, app, windows, ChargerStart)
    bind_charger_wake(pair)
    pair.bind_pointer(controller("charger"), BOARD_CHARGER)
    for cpu in pair.both:
        prepare_events(cpu)
        cpu.write(at("timer_rate"), "I", 24000000)

    def start(sample):
        for cpu in pair.both:
            cpu.prepare([sample] * 20, 5)
        pair.call("charge_init", 0, BOARD_CHARGER, result=True, budget=30000)

    def poll(count, events=(), *, sample=3):
        for _ in range(count):
            for cpu in pair.both:
                cpu.sample(sample)
                poll_charge(cpu)
                require(cpu.events == [("charge", code) for code in events], "Charger event order")
            pair.check("charge across restart")
            require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Charger SPI")
            for cpu in pair.both:
                cpu.p33.accesses.clear()

    start(3)
    poll(25)
    pair.call("charge_wakeup_isr")
    for cpu in pair.both:
        cpu.p33.regs[SOURCE] = 64
    poll(25)
    timers = pair.factory.read(INPUT_TIMER, "2I")
    require(all(timers), "Both filters active before restart")
    start(0)
    require(pair.factory.read(ONLINE, "B") == (0,), "Offline at restart")
    require(pair.factory.read(INPUT_TIMER, "2I") == timers, "Keep timers across restart")
    poll(1, (4, 0, 2))  # INPUT, START and FULL share the next tick.
    require(pair.factory.read(INPUT_TIMER, "2I") == (0, 0), "Both timers released")

    poll(1)  # Collect both cancelled timers.
    # A second offline probe clears the indicator but preserves the last
    # stable input. Recovery must not repeat INPUT or START.
    start(0)
    indicator = controller("charge_active")
    require(pair.factory.read(indicator, "B") == (0,), "Clear indicator on restart")
    pair.call("sub_wakeup_isr")
    poll(50)
    require(pair.factory.read(indicator, "B") == (0,), "Wait for a stable input")
    poll(1)
    require(pair.factory.read(indicator, "B") == (1,), "Restore indicator")

    # First lose the battery comparator (KEEP), then 5 V (CLOSE, OFF).
    # Restart one sample before each transition and again at the same
    # threshold with that state already latched. Only the first posts events.
    for sample, delay, events in ((1, 50, (3,)), (0, 110, (1, 5))):
        for expected in (events, ()):
            poll(1, sample=sample)  # Collect the cancelled input timer.
            pair.call("sub_wakeup_isr")
            poll(delay, sample=sample)
            handle = pair.factory.read(INPUT_TIMER, "I")
            start(0)
            require(handle[0] and pair.factory.read(INPUT_TIMER, "I") == handle,
                    "Preserve input timer across restart")
            poll(1, expected, sample=sample)
            require(pair.factory.read(INPUT_TIMER, "I") == (0,), "Stop at the last sample")
            require(pair.factory.read(ONLINE, "B") == (sample,), "Stable supply after restart")
    return pair.results()


def test_start(elf, app):
    pair = MemoryPair(elf, app, (*TIMER_RAM, (BOARD_CHARGER, 8), (CONFIG, 8),
                                 (at("board_pins"), 8), *CONTROL, (CONTROLLER, 412),
                                 (controller("charger"), 16), *WAKE_WINDOWS), ChargerStart)
    bind_charger_wake(pair)
    rng = random.Random(0x1E0C5F0)
    for i, (trim, target) in enumerate(itertools.product(range(16), (0, 4, 8, 10, 15, 255))):
        samples = [rng.randrange(1, 4) for _ in range((0, 5, 6, 7, 20)[i % 5])]
        online = len(samples) >= 6
        samples += [0] * (20 - len(samples))
        rng.shuffle(samples)
        rate = (24000000, 32768, 12500000, 96000000)[i % 4]
        next_rate = 48000000 if i % 3 == 0 else rate
        # Both policy flags vary independently of the current codes. SI
        # programs the two limits even when charging is disabled.
        full, current = rng.randrange(8), rng.randrange(16)
        settings = (i >> 1 & 1, i >> 2 & 1, target, full, current, i % 2, 100)
        for device in pair.both:
            device.write(at("timer_rate"), "I", rate)
            # Leave the board defaults intact so a driver reading them directly fails.
            device.write(CONFIG, "6BH", *settings)
            # A warm restart clears the charging indicator independently
            # of the external power bit in the reply to Main.
            device.write(INPUT_POWER, "B", 1)
            device.write(controller("charge_active"), "B", 1)
            device.prepare(samples, trim | 0xAD00, next_rate)
        pair.call("charge_init", 0, CONFIG, result=True, budget=30000)
        a, b = pair.both
        require(a.io == b.io and a.p33.regs == b.p33.regs, f"Charger startup {i}")
        require(a.p33.regs[0x1B] >> 4 == current and a.p33.regs[0x1C] >> 4 & 7 == full,
                "Charge and termination current codes")
        require(a.p33.regs[0x1A] & 3 == 0, "Charger and bandgap left off")
        for device in pair.both:
            require(device.read(controller("charger"), "I") == (CONFIG,),
                    "Charger retains the supplied configuration")
            # Each sample tests sys, lsb, uart and timer in order.
            query = [(b"timer", name) for name in (b"sys", b"lsb", b"uart", b"timer")]
            clocks = [tuple(map(device.text, pair)) for pair in device.clocks]
            require(clocks == query * 20, "Comparator clock lookup order")
            expected = [hz // 1000000 * 1000 for hz in (rate, next_rate) for _ in range(10)]
            require(device.periods == expected, "Comparator sample clock")
            require(device.read(INPUT_POWER, "B") == (1,), "Keep the supply report")
            require(device.read(controller("charge_active"), "B") == (0,), "Reset charge indicator")
            require(device.read(ONLINE, "BB") == (int(online), 1), "Detection threshold")
            require(device.read(PIN_TABLE + 7 * 4, "4B") == (0, 0, 0, 63), "Charger input on AUX0")
            require(device.p33.regs[0xC7] & 63 == 58 and not device.p33.regs[0x90] & 128,
                    "Route and mask the charger wake channel")
            device.io.clear()
            device.p33.accesses.clear()

    # A missing board descriptor clears the saved pointer and enters the
    # same interrupt-masked wait as a failed bus assertion. No charger
    # control register should be touched before the descriptor is valid.
    for device in pair.both:
        device.write(LOCK_DEPTH, "I", 0)
        device.cpu.set_reg("icfg", 0x300)
        try:
            device.call("charge_init", 0, 0, budget=128)
        except AssertionError as error:
            if not str(error).startswith("Execution budget exhausted"):
                raise
        else:
            raise AssertionError("Charger started without a descriptor")
        wait = device.cpu.pc
        require(device.run(1) == 1 and device.cpu.pc == wait, "Charger assertion wait")
        require(device.read(LOCK_DEPTH, "I") == (1,) and not device.cpu.get_reg("icfg") & 0x200,
                "Interrupt mask during charger assertion")
        require(device.read(controller("charger"), "I") == (0,), "Clear missing charger descriptor")
        require(not device.io and not device.p33.accesses, "Charger I/O without a descriptor")
    pair.check("Missing charger descriptor")
    return pair.results()
