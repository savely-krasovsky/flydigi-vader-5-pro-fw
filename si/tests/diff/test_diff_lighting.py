"""Compare the editable profile, playback state and queued changes."""

import itertools
import random
from collections import Counter

from addresses import at, field, size
from baseband import registers
from board import CONTROLLER, INPUT, RX, controller, packet
from kernel import SCHEDULER_WINDOWS, seed_scheduler
from led import LED_DMA, READY, Lights
from machine import Machine, require
from pointers import moved_pointers

PATTERNS = at("patterns")
ACTIVE = controller("active_pattern")
LENGTH = size("Pattern")
BANKS = 22
# The two one-byte counters precede the controller in the factory image.
STATE = ((at("tws_repeats"), 1), (at("tws_esco_countdown"), 1), (CONTROLLER, 5008))


def test_lighting(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    rng = random.Random(0x1E02A42)
    counts = Counter()
    defaults = factory.load(PATTERNS, BANKS * LENGTH)
    require(defaults == rebuilt.load(PATTERNS, BANKS * LENGTH), "Initial lighting profiles")

    def run(name, args, current, phase, same=False, source=None):
        state = [(addr, rng.randbytes(length)) for addr, length in STATE]
        upload = source or rng.randbytes(LENGTH + 1)
        for machine in (factory, rebuilt):
            for addr, data in state:
                machine.store(addr, data)
            machine.store(PATTERNS, defaults[:LENGTH])
            machine.store(INPUT, upload)
            machine.write(controller("bank"), "B", current)
            machine.write(controller("phase"), "I", phase)
            if same:
                machine.store(ACTIVE, defaults[:LENGTH])
            machine.call(name, *args)
        for addr, length in (*STATE, (PATTERNS, BANKS * LENGTH),
                             (INPUT, len(upload))):
            require(factory.load(addr, length) == rebuilt.load(addr, length),
                    f"{name}{args} current={current} phase={phase}, region {addr:#x}")
        counts[name] += 1

    for bank, phase, mode in itertools.product((*range(BANKS + 1), 255, 256, 257, 0xFFFFFFFF),
                                               (0, 1, 2), (0, 1, 2, 0x101, 0xFFFFFFFF)):
        for current in (bank & 255, 0, 17):
            run("animation_select", (bank, mode), current, phase)
        run("animation_loop", (bank,), 0, phase, same=True)
        run("display_loop", (bank,), 0, phase)
    for length, phase, current, same in itertools.product((0, 30, 319, 320, 321, 65535),
                                                          (0, 1, 2), (0, 1), (False, True)):
        data = defaults[:LENGTH] if same else None
        run("patterns_upload", (INPUT, length), current, phase, source=data)
    # The display wrapper checks the low byte, then forwards the full bank
    # number. The callee's own range check can hide a missing wrapper guard.
    for machine in (factory, rebuilt):
        machine.hook("animation_select",
                     lambda bank, mode, *_, machine=machine: machine.events.append((bank, mode)))
    for bank in (*range(512), 0xFFFFFF00, 0xFFFFFFFF):
        factory.call("display_loop", bank)
        rebuilt.call("display_loop", bank)
        expected = [(bank, 0)] if bank & 255 < BANKS else []
        require(factory.events == rebuilt.events == expected, "Display bank guard")
        counts["Display bank guard"] += 1

    # Interpolation can overshoot both ends when a tick outlives its frame.
    for value in (-(1 << 31), -65536, *range(-2, 258), 65536, (1 << 31) - 1):
        expected = min(255, max(0, value))
        for cpu in (factory, rebuilt):
            require(cpu.call("clamp_channel", value & 0xFFFFFFFF) == expected,
                    "Channel saturation")
        counts["clamp_channel"] += 1
    return counts, factory.coverage()


def test_output(elf, app):
    factory, rebuilt = Lights(app=app), Lights(elf=elf)
    rng = random.Random(0x1E0A59C)
    counts = Counter()
    windows = (*STATE, (LED_DMA, size("led_dma")), (INPUT - 4, 44))

    def compare_state(name):
        for a, length in (*windows, *SCHEDULER_WINDOWS):
            before = factory.load(a, length)
            after = rebuilt.load(a, length)
            before = moved_pointers(a, before, after, rebuilt.image.moved)
            if before != after:
                i = next(i for i, (x, y) in enumerate(zip(before, after)) if x != y)
                raise AssertionError(f"{name} {counts[name]} at {a+i:#x}: "
                                     f"{before[i]} != {after[i]}")
        require(factory.regs == registers(rebuilt), f"{name} peripheral registers")
        require(factory.io == rebuilt.io, f"{name} {counts[name]} I/O")
        require(factory.events == rebuilt.events, f"{name} system calls")
        require(factory.waveform == rebuilt.waveform, f"{name} waveform")
        counts[name] += 1

    # A stalled prime byte times out. Startup still initializes the DMA
    # interrupt, semaphore and initial bank.
    limit = (1 << 20) - 1
    for latency in (limit + 1, 7, 0):
        for machine in (factory, rebuilt):
            machine.io.clear()
            machine.start_leds(latency)
            require(machine.busy_reads == min(limit, latency), "LED SPI poll count")
            require(machine.priming == (latency >= limit), "LED SPI timeout")
            require(machine.tokens == 1, "LED semaphore")
        compare_state("LED startup")

    def run(name, args=(), *, bank=0, phase=0, pending=0, next_bank=0,
            cursor=0, first=0, last=9, level=100, interval=40, tick=0, dock=0, result=0):
        initial = [(a, rng.randbytes(n)) for a, n in windows]
        for device in (factory, rebuilt):
            device.io.clear()
            device.waveform = None
            for a, data in initial:
                device.store(a, data)
            task = seed_scheduler(device)[-1]
            device.call("os_sem_create", READY, int(result != 11))
            if result == 3:
                device.cpu.set_reg("icfg", 0x208)
            if result == 11:
                device.write(task + field("Task.delay_aborted"), "B", 1)
            device.write(controller("bank"), "BB", bank, next_bank)
            device.write(controller("animation_tick"), "H", tick)
            device.write(controller("bank_pending"), "B", pending)
            device.write(controller("playback"), "BBHB", cursor, last, interval, level)
            device.write(controller("phase"), "I", phase)
            device.write(controller("active_pattern.first"), "B", first)
            device.write(at("board", "display.mode"), "B", dock)
            device.call(name, *args, budget=10000)
        compare_state(name)

    for length in (0, 1, 29, 30, 31, 240, 255, 320):
        run("led_upload", (INPUT, length))
    for result in (0, 3, 11):
        run("led_submit", result=result)
        for pending in (False, True):
            for machine in (factory, rebuilt):
                machine.io.clear()
                machine.finish_leds(pending)
            compare_state("LED IRQ")

    for phase, pending, successor, dock in itertools.product(
            range(3), (0, 1), (*range(22), 22, 255), (0, 4)):
        run("render_tick", phase=phase, pending=pending, next_bank=successor, dock=dock)
    for interval, level, phase in itertools.product((0, 1, 2, 10, 100, 2550, 65535),
                                                    (0, 1, 20, 99, 100, 255), (0, 1)):
        for tick in sorted({0, 1, max(0, interval - 1), interval, 65534, 65535}):
            last = rng.randrange(10)
            first = rng.randrange(last + 1)
            for cursor in (first, last):
                run("render_tick", phase=phase, cursor=cursor, first=first, last=last,
                    interval=interval, level=level, tick=tick)

    # Let all built-in profiles run through a complete keyframe cycle.
    for bank in range(BANKS):
        for machine in (factory, rebuilt):
            machine.store(CONTROLLER, bytes(5000))
            machine.write(at("board", "display.mode"), "B", 0)
            machine.write(controller("bank"), "B", 255)
            seed_scheduler(machine)
            machine.call("os_sem_create", READY, 1)
            machine.call("animation_loop", bank)
        last, interval = factory.read(controller("active_pattern.last"), "BB")
        for frame in range(last + 1):
            for machine in (factory, rebuilt):
                machine.io.clear()
                machine.write(controller("animation_tick"), "H", 10 * interval - 1)
                machine.call("render_tick", budget=10000)
                machine.finish_leds()
            compare_state("built-in keyframes")
    return counts, factory.coverage()


def test_transfers(elf, app):
    factory, rebuilt = Lights(app=app), Lights(elf=elf)
    rng = random.Random(0x1E04824)
    counts = Counter()
    for machine in (factory, rebuilt):
        machine.start_leds()
        machine.start()
        for port, data, func in (("animation", "pattern_buffer", "patterns_upload"),
                                 ("colors", "color_buffer", "led_upload")):
            expected = (machine.at(at(data)), size(data), 0, 0, machine.symbols[func])
            require(machine.read(at("board", port), "IHBxHxxI") == expected,
                    f"Wrong initial {func} descriptor")

    def chunks(command, data):
        total = (len(data) + 23) // 24
        for i in range(total):
            block = data[i * 24:i * 24 + 24]
            yield packet(command, bytes([i, total, len(block)]) + block)

    def transfer(frame):
        responses = []
        # The two callback pointers were checked against their respective
        # ELF entry points above. Compare everything on either side.
        complete = field("Upload.complete")
        windows = ((at("board", "animation"), complete), (at("board", "colors"), complete),
                   (at("board", "pairing"), 16), (PATTERNS, BANKS * LENGTH),
                   (RX, 32), (at("main_tx"), 32), (at("pattern_buffer"), size("pattern_buffer")),
                   (at("color_buffer"), size("color_buffer")), (LED_DMA, size("led_dma")),
                   (CONTROLLER, 260),
                   (controller("bank_pending"), 92), (controller("select_enabled"), 4632))
        for machine in (factory, rebuilt):
            machine.io.clear()
            machine.waveform = None
            reply = machine.transaction(frame)
            if machine.waveform:
                machine.finish_leds()
            state = [machine.load(a, n) for a, n in windows]
            responses.append((reply, state, machine.io, machine.events, machine.waveform))
        original, linked = responses[0][1], responses[1][1]
        original[:] = [moved_pointers(a, before, after, rebuilt.image.moved)
                       for (a, _), before, after in zip(windows, original, linked)]
        require(responses[0] == responses[1], f"Upload mismatch after {frame[:7]!r}")

    # Start a task-side transfer between two chunks of a colour upload.
    # The final SPI1 IRQ can replace the SPI2 source before its completion.
    first, last = chunks(0x33, b"\xff" * 30)
    transfer(first)
    for machine in (factory, rebuilt):
        machine.store(INPUT, bytes(30))
        machine.call("led_upload", INPUT, 30, budget=10000)
        require(machine.tokens == 0 and machine.waveform == b"\xc0" * 240 + b"\0",
                "Task started a black LED frame")
    transfer(last)
    for machine in (factory, rebuilt):
        require(machine.tokens == 1 and machine.waveform == b"\xfc" * 240 + b"\0",
                "SPI1 replaced the outstanding LED frame before the only SPI2 completion")
    counts["overlapping LED transfers"] += 1

    for n, m in ((320, 30), (319, 30), (321, 31), (400, 100), (401, 101), (320, 29)):
        pattern = rng.randbytes(n)
        colors = rng.randbytes(m)
        for pair in itertools.zip_longest(chunks(0x31, pattern), chunks(0x33, colors)):
            for frame in pair:
                if frame:
                    transfer(frame)
        counts["interleaved uploads"] += 1
    return counts, factory.coverage()
