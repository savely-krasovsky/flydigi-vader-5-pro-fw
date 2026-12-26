"""Compare the editable profile, playback state and queued changes."""

import itertools
import random
from collections import Counter

from board import BOARD, CONTROLLER, INPUT
from machine import Machine, require

PATTERNS = 0x2DB9
ACTIVE = CONTROLLER + 4677
LENGTH = 320
BANKS = 22
SELECT = 0x1E02A42
LOOP = 0x1E02AC0
UPLOAD = 0x1E04824


def compare(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    rng = random.Random(SELECT)
    counts = Counter()
    defaults = factory.cpu.peek(PATTERNS, BANKS * LENGTH)
    require(defaults == rebuilt.cpu.peek(PATTERNS, BANKS * LENGTH), "Initial lighting profiles")

    def run(pc, name, args, current, phase, same=False, source=None):
        state = rng.randbytes(5016)
        upload = source or rng.randbytes(LENGTH + 1)
        for machine, entry in ((factory, pc), (rebuilt, name)):
            machine.cpu.poke(CONTROLLER - 8, state)
            machine.cpu.poke(PATTERNS, defaults[:LENGTH])
            machine.cpu.poke(INPUT, upload)
            machine.write(CONTROLLER + 9, "B", current)
            machine.write(CONTROLLER + 1964, "I", phase)
            if same:
                machine.cpu.poke(ACTIVE, defaults[:LENGTH])
            machine.call(entry, *args)
        for addr, size in ((CONTROLLER - 8, 5016), (PATTERNS, BANKS * LENGTH),
                           (INPUT, len(upload))):
            require(factory.cpu.peek(addr, size) == rebuilt.cpu.peek(addr, size),
                    f"{name}{args} current={current} phase={phase}, region {addr:#x}")
        counts[name] += 1

    for bank, phase, mode in itertools.product((*range(BANKS + 1), 255, 256, 257, 0xFFFFFFFF),
                                               (0, 1, 2), (0, 1, 2, 0x101, 0xFFFFFFFF)):
        for current in (bank & 255, 0, 17):
            run(SELECT, "animation_select", (bank, mode), current, phase)
        run(LOOP, "animation_loop", (bank,), 0, phase, same=True)
        run(0x1E042CC, "display_loop", (bank,), 0, phase)
    for length, phase, current, same in itertools.product((0, 30, 319, 320, 321, 65535),
                                                          (0, 1, 2), (0, 1), (False, True)):
        data = defaults[:LENGTH] if same else None
        run(UPLOAD, "patterns_upload", (INPUT, length), current, phase, source=data)
    # The display wrapper checks the low byte, then forwards the full bank
    # number. The callee's own range check can hide a missing wrapper guard.
    factory.hook(SELECT, lambda bank, mode, *_: factory.events.append((bank, mode)))
    rebuilt.hook(rebuilt.symbols["animation_select"],
                 lambda bank, mode, *_: rebuilt.events.append((bank, mode)))
    for bank in (*range(512), 0xFFFFFF00, 0xFFFFFFFF):
        factory.call(0x1E042CC, bank)
        rebuilt.call("display_loop", bank)
        expected = [(bank, 0)] if bank & 255 < BANKS else []
        require(factory.events == rebuilt.events == expected, "Display bank guard")
        counts["Display bank guard"] += 1

    # Interpolation can overshoot both ends when a tick outlives its frame.
    for value in (-(1 << 31), -65536, *range(-2, 258), 65536, (1 << 31) - 1):
        expected = min(255, max(0, value))
        for cpu, entry in ((factory, 0x1E0A588), (rebuilt, "clamp_channel")):
            require(cpu.call(entry, value & 0xFFFFFFFF) == expected, "Channel saturation")
        counts["clamp_channel"] += 1
    return counts, factory.coverage()


def compare_output(elf, app):
    from led import LED_DMA, Lights, READY
    from kernel import SCHEDULER_WINDOWS, seed_scheduler

    factory, rebuilt = Lights(app=app), Lights(elf=elf)
    rng = random.Random(0x1E0A59C)
    counts = Counter()
    windows = ((CONTROLLER - 8, 5016), (LED_DMA - 4, 252), (INPUT - 4, 44))

    def compare_state(name):
        for a, size in (*windows, *SCHEDULER_WINDOWS):
            before = factory.cpu.peek(a, size)
            after = rebuilt.cpu.peek(a, size)
            if before != after:
                i = next(i for i, (x, y) in enumerate(zip(before, after)) if x != y)
                raise AssertionError(f"{name} {counts[name]} at {a+i:#x}: {before[i]} != {after[i]}")
        require(factory.regs == rebuilt.regs, f"{name} peripheral registers")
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

    def run(name, address, args, *, bank=0, phase=0, pending=0, next_bank=0,
            cursor=0, first=0, last=9, level=100, interval=40, tick=0, dock=0, result=0):
        initial = [(a, rng.randbytes(n)) for a, n in windows]
        for device, target in ((factory, address), (rebuilt, name)):
            device.io.clear()
            device.waveform = None
            for a, data in initial:
                device.cpu.poke(a, data)
            task = seed_scheduler(device)[-1]
            device.call(device.symbols.get("semaphore_create", 0x2424), READY, int(result != 11))
            if result == 3:
                device.cpu.set_reg("icfg", 0x208)
            if result == 11:
                device.write(task + 89, "B", 1)
            device.write(CONTROLLER + 9, "BB", bank, next_bank)
            device.write(CONTROLLER + 134, "H", tick)
            device.write(CONTROLLER + 280, "B", pending)
            device.write(CONTROLLER + 1892, "BBHB", cursor, last, interval, level)
            device.write(CONTROLLER + 1964, "I", phase)
            device.write(ACTIVE + 3, "B", first)
            device.write(BOARD + 104, "B", dock)
            device.call(target, *args, budget=10000)
        compare_state(name)

    for size in (0, 1, 29, 30, 31, 240, 255, 320):
        run("led_upload", 0x1E04910, (INPUT, size))
    for result in (0, 3, 11):
        run("led_submit", 0x1E0485C, (), result=result)
        for pending in (False, True):
            for machine in (factory, rebuilt):
                machine.io.clear()
                machine.finish_leds(pending)
            compare_state("LED IRQ")

    for phase, pending, successor, dock in itertools.product(range(3), (0, 1), (*range(22), 22, 255),
                                                            (0, 4)):
        run("render_tick", 0x1E0A59C, (), phase=phase, pending=pending, next_bank=successor, dock=dock)
    for interval, level, phase in itertools.product((0, 1, 2, 10, 100, 2550, 65535),
                                                    (0, 1, 20, 99, 100, 255), (0, 1)):
        for tick in sorted({0, 1, max(0, interval - 1), interval, 65534, 65535}):
            last = rng.randrange(10)
            first = rng.randrange(last + 1)
            for cursor in (first, last):
                run("render_tick", 0x1E0A59C, (), phase=phase, cursor=cursor, first=first, last=last,
                    interval=interval, level=level, tick=tick)

    # Let all built-in profiles run through a complete keyframe cycle.
    for bank in range(BANKS):
        for machine in (factory, rebuilt):
            machine.cpu.poke(CONTROLLER, bytes(5000))
            machine.write(BOARD + 104, "B", 0)
            machine.write(CONTROLLER + 9, "B", 255)
            seed_scheduler(machine)
            machine.call(machine.symbols.get("semaphore_create", 0x2424), READY, 1)
            machine.call(machine.symbols.get("animation_loop", LOOP), bank)
        last, interval = factory.read(ACTIVE + 4, "BB")
        for frame in range(last + 1):
            for machine in (factory, rebuilt):
                machine.io.clear()
                machine.write(CONTROLLER + 134, "H", 10 * interval - 1)
                machine.call(machine.symbols.get("render_tick", 0x1E0A59C), budget=10000)
                machine.finish_leds()
            compare_state("built-in keyframes")
    return counts, factory.coverage()


def compare_transfers(elf, app):
    from board import RX, packet
    from led import LED_DMA, Lights

    factory, rebuilt = Lights(app=app), Lights(elf=elf)
    rng = random.Random(0x1E04824)
    counts = Counter()
    for machine in (factory, rebuilt):
        machine.start_leds()
        machine.start()
        for offset, data, cap, func, address in ((60, 0x6A4C, 400, "patterns_upload", 0x1E04824),
                                                 (76, 0x6BDC, 100, "led_upload", 0x1E04910)):
            expected = (data, cap, 0, 0, machine.symbols.get(func, address))
            require(machine.read(BOARD + offset, "IHBxHxxI") == expected,
                    f"Wrong initial {func} descriptor")

    def chunks(command, data):
        total = (len(data) + 23) // 24
        for i in range(total):
            block = data[i * 24:i * 24 + 24]
            yield packet(command, bytes([i, total, len(block)]) + block)

    def transfer(frame):
        responses = []
        for machine in (factory, rebuilt):
            machine.io.clear()
            machine.waveform = None
            reply = machine.transaction(frame)
            if machine.waveform:
                machine.finish_leds()
            # The two callback pointers were checked against their respective
            # ELF entry points above. Compare everything on either side.
            state = [machine.cpu.peek(a, n) for a, n in
                     ((BOARD + 60, 12), (BOARD + 76, 12), (BOARD + 92, 16),
                      (PATTERNS, BANKS * LENGTH), (RX, LED_DMA + 244 - RX),
                      (CONTROLLER, 260), (CONTROLLER + 280, 92), (CONTROLLER + 376, 4632))]
            responses.append((reply, state, machine.io, machine.events, machine.waveform))
        require(responses[0] == responses[1], f"Upload mismatch after {frame[:7]!r}")

    for n, m in ((320, 30), (319, 30), (321, 31), (400, 100), (401, 101), (320, 29)):
        pattern = rng.randbytes(n)
        colors = rng.randbytes(m)
        for pair in itertools.zip_longest(chunks(0x31, pattern), chunks(0x33, colors)):
            for frame in pair:
                if frame:
                    transfer(frame)
        counts["interleaved uploads"] += 1
    return counts, factory.coverage()
