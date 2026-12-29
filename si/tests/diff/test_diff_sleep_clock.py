"""Measure the RC timer through IRQ 26 and the P33 timing registers."""

from addresses import at, field, size
from app_stages import SLEEP_SOURCE, SLEEP_TIMERS, call_stage
from board import controller
from context import Contexts
from machine import OK, RETURN, VECTORS, require
from sleep import PMU_CONTROL, POWER
from test_diff_kernel import KernelPair

CONTROL, COUNT = 0x1E3600, 0x1E3604

IRQ = 26
CLOCK_WINDOWS = ((POWER, size("power")), (controller("flash_pins.drive"), 4),
                 (controller("rc_enabled"), 24),
                 (controller("rc_history"), size("Controller.rc_history")))


class Clock(Contexts):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update({CONTROL: 0, COUNT: 0})


class ClockPair(KernelPair):
    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.regs == b.regs and a.writes == b.writes, f"{name}: timer registers")
        require(a.p33.accesses == b.p33.accesses and a.p33.regs == b.p33.regs,
                f"{name}: P33 timing")
        for device in self.both:
            device.p33.accesses.clear()
            device.writes.clear()


def test_sources(elf, app):
    # The factory stage begins after clock calibration and flash routing.
    # Supply the same clock choices through the rebuilt driver's board data.
    pair = ClockPair(elf, app, CLOCK_WINDOWS, Clock)
    callback = pair.bind_pointer(controller("rc_ready"), "rc_calibrate")
    vector = pair.bind_pointer(VECTORS + IRQ * 4, "rc_timer_irq")
    for source, startup, running in ((2, 0, False), (1, 0, False),
                                     (0, 0, False), (0, 125, True)):
        for cpu, ready, irq in zip(pair.both, callback, vector, strict=True):
            cpu.store(controller("rc_enabled"), bytes(24))
            cpu.write(VECTORS + 4 * IRQ, "I", 0)
            cpu.regs[PMU_CONTROL] = 0
            cpu.regs[CONTROL] = int(running)
            cpu.p33.regs[5] = 0xD9
            cpu.write(at("power", "frequency"), "I", 24000000)
            if cpu.factory:
                cpu.write(at("power", "source"), "3B", source, source, source)
                cpu.write(at("power", "weak_level"), "B", 4)
                cpu.write(at("power", "oscillator_hz"), "2I", 24000000, startup)
                cpu.cpu.set_reg(4, at("power", "flags"))
                cpu.cpu.set_reg(8, POWER)
                call_stage(cpu, SLEEP_SOURCE, SLEEP_TIMERS)
            else:
                cpu.hook("sleep_clock_set", lambda *_: 0)
                cpu.hook("flash_route", lambda *_: 0)
                cpu.hook("sleep_timer_start", lambda *_: 0)
                config = cpu.call_stack
                defaults = cpu.symbols["board_power"]
                cpu.store(config, cpu.load(defaults, cpu.image.size("PowerConfig")))
                cpu.write(config + cpu.image.field("PowerConfig.source"), "B", source)
                cpu.write(config + cpu.image.field("PowerConfig.startup_us"), "I", startup)
                cpu.call(SLEEP_SOURCE.function, config)
            require(cpu.p33.regs[5] == 0xEE, "VDDIOM and VDDIOW preserve the other P33 bits")
            require(cpu.read(at("power", "delay_scale"), "B") == (192,), "Standby delay at boot")
            selector = (0x44, 0x43, 0x71)[source]
            require(cpu.p33.regs[0x31] == cpu.p33.regs[0x54] == selector,
                    "PMU and timer clock selection")
            frequency = 375000 if source == 2 else 24000000
            overhead = 1500 if source else startup + 3500
            intervals = (overhead, 1, 1150, 1500, 1500)
            ticks = [(frequency * us + 999999) // 1000000 for us in intervals]
            require(cpu.read(at("power", "overhead"), "4I") ==
                    (ticks[0], ticks[1], sum(ticks), overhead),
                    "Startup timing with separately rounded margins")
            if source == 0:
                require(cpu.read(controller("rc_enabled"), "B3xB3xB") == (1, 1, 1) and
                        cpu.read(controller("rc_ready"), "I") == (ready,) and
                        cpu.read(VECTORS + 4 * IRQ, "I") == (irq,), "RC startup and vector")
                writes = [v for address, v in cpu.writes if address == CONTROL]
                require(writes == ([] if running else [64, 0, 2, 3]),
                        "Only start a stopped RC timer")
            else:
                require(cpu.read(VECTORS + 4 * IRQ, "I") == (0,), "No RC vector for a crystal")
        pair.check("app_core")
    return pair.results()


def test_sleep_clock(elf, app):
    pair = ClockPair(elf, app, CLOCK_WINDOWS, Clock)
    # A four-bit exponent rounds up to the next power of two and
    # saturates for a delay beyond 32768 low-power clock cycles.
    boundaries = {ticks for i in range(16) for ticks in (1 << i, (1 << i) + 1)}
    for ticks in sorted(boundaries | {0, 65535}):
        delay = pair.call("delay_exponent", ticks, result=True)
        require(delay == min(15, max(0, ticks - 1).bit_length()), "P33 delay boundary")

    for hz in (0, 1, 16000, 32000, 32768, 100000, 128000, 999999, 1000000, 1000001,
               12000000, 24000000, 48000000, 0xFFFFFFFF):
        pair.call("sleep_clock_set", hz)
        rate = hz >> 6 if hz > 1000000 else hz
        period = 10**9 // rate if rate else 0
        delays = []
        for ns in [10000] * 5 + [1000000, 100000]:
            ticks = (ns // period) & 0xFFFF if period else 0
            delays.append(min(15, max(0, ticks - 1).bit_length()))
        for device in pair.both:
            require(device.load(at("power", "stabilization"), 7) == bytes(delays),
                    "PMU delay exponents")
            packed = sum(delay << (4 * i) for i, delay in enumerate(delays))
            burst = bytes(device.p33.regs[i] for i in range(0x38, 0x3C))
            require(burst == packed.to_bytes(4, "little"), "P33 stabilization nibbles")
    for device in pair.both:
        device.call(device.symbols["interrupt_register"], IRQ, 2,
                    device.symbols["rc_timer_irq"])

    pair.bind_pointer(controller("rc_ready"), "rc_calibrate")
    for source in (0, 1):
        for device in pair.both:
            device.write(controller("rc_warmup"), "B", 0)
            device.write(controller("rc_enabled"), "B3xB3xB3xIII",
                         1, source, 1, 0, 0, at("rc_calibrate"))
            device.store(controller("rc_history"), bytes(size("Controller.rc_history")))
        history = []
        for index in range(25):
            sample = (468750 << source) + (index - 12) * 17 if index != 5 else 0
            if sample:
                history = history[1:] + [sample] if history else [sample] * 20
            for device in pair.both:
                device.regs[COUNT] = sample
                device.interrupt(IRQ, budget=20000)
                require(device.read(controller("rc_period"), "I") == (sum(history) // 20,),
                        "RC rolling average")
            pair.check("RC measurement")
        for device in pair.both:
            require(device.read(controller("rc_warmup"), "B") == (255,) and
                    device.read(controller("rc_ready"), "I") == (0,), "One-shot calibration")
            device.write(controller("rc_average"), "B", 0)
            previous = device.load(controller("rc_history[1]"), 80)
            device.regs[COUNT] = 0x12345678
            device.interrupt(IRQ)
            require(device.read(controller("rc_history"), "I") == (0x12345678,) and
                    device.load(controller("rc_history[1]"), 80) == previous,
                    "Disabled averaging must write before the sample window")
        pair.check("RC averaging disabled")
        pair.call("rc_timer_enable", 0)
    return pair.results()


def test_requests(elf, app):
    first, ops, callbacks = 0x18800, 0x18C00, 0x1DF1000
    pair = ClockPair(elf, app, (*CLOCK_WINDOWS, (first, 32)), Clock)
    for device in pair.both:
        device.write(POWER, "2I", POWER, POWER)
        device.write(at("power", "defer_sleep"), "B", 1)
    pair.call("power_request_sleep")
    pair.call("power_cancel_sleep")
    for device in pair.both:
        device.write(at("power", "defer_sleep"), "B", 0)
        device.write(at("power", "flags"), "B", 4)
        device.write(controller("rc_enabled"), "B3xB3xB3xI", 1, 1, 1, 937500)
        device.write(ops + field("PowerOps.timeout"), "3I", callbacks, callbacks + 2, callbacks + 4)
        for phase in range(3):
            def callback(context, duration, *_, step=phase, board=device):
                board.events.append((step, context, duration if step == 2 else None))
                if not step:
                    return board.timeout if not context else 45000
            device.hook(callbacks + 2 * phase, callback)
    pair.call("power_request_sleep")
    for index in range(2):
        for device in pair.both:
            device.write(first + index * 16 + field("PowerClient.context"), "2I", index, ops)
        pair.call("list_add_tail", first + index * 16, POWER)
    for source, active in ((0, 2), (2, 0), (2, 2), (1, 1), (1, 2)):
        for usec in (0, 1501, 1502, 4000, 8000, 15001, 100000):
            for device in pair.both:
                device.write(at("power", "overhead"), "4I", 50, 20, 200, 1500)
                device.write(at("power", "source"), "BB", source, active)
                device.write(at("power", "frequency"), "3I", 32768, 24000000, 204)
                device.timeout = usec
            pair.call("power_request_sleep", budget=24000)
            require(pair.factory.events == pair.rebuilt.events, "Client sleep callbacks")
            if (source, active) == (1, 2) and usec > 1501:
                require(pair.factory.read(at("power", "frequency"), "I") == (0,) and
                        len(pair.factory.events) == 2, "Source 1 selection has no rate")
            elif usec > 10000:
                require(len(pair.factory.events) == 6, "Clients did not suspend")

    # An active client counter blocks reprogramming after the timeout
    # vote. Run past the status read and verify the stationary branch.
    for device in pair.both:
        device.write(at("power", "source"), "BB", 2, 2)
        device.p33.regs[0x35] = 2
        device.timeout = 45000
        device.events.clear()
        entry = device.symbols["power_request_sleep"]
        status = device.symbols["sleep_timer_active"]
        core = device.cpu
        core.pc = entry
        core.set_reg("sp", device.call_stack)
        core.set_reg("rets", RETURN)
        core.add_breakpoint(status)
        require(device.resume(entry, 5000, (status,)) == status, "Client timer status")
        core.del_breakpoint(status)
        require(device.run(512) == 512 and core.status == OK, "Active client timer")
        spin = core.pc
        require(core.step() == 1 and core.pc == spin, "Reprogramming a running counter")
        require(device.events == [(0, 0, None), (0, 1, None)], "Timeout votes only")
    pair.check("active timer reprogramming")
    return pair.results()
