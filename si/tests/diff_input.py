"""Sample getters, IMU shift and Switch packing with identical random histories."""

import random
import struct
from collections import Counter

from board import Board, CONTROLLER, INPUT, packet
from machine import Machine, require

GETTERS = {
    "battery": 0x1E0472C, "lx": 0x1E04740, "ly": 0x1E04754,
    "rx": 0x1E0476C, "ry": 0x1E04780, "gyro_x": 0x1E04798,
    "gyro_y": 0x1E047A8, "gyro_z": 0x1E047BE, "accel_x": 0x1E047CE,
    "accel_y": 0x1E047DE, "accel_z": 0x1E047F4, "lt": 0x1E04804,
    "rt": 0x1E04814,
}
PUSH = 0x1E0499E
PACK = 0x1E057F0


def compare(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    rng = random.Random(PUSH)
    count = Counter()
    edges = (0x8000, 0, 0x7FFF, 0xFFFF, 0xFF, 1)
    for i in range(512):
        initial = bytearray(rng.randbytes(1344))
        if i < len(edges):
            values = edges[i:] + edges[:i]
            struct.pack_into("<6H", initial, 944 + 10, *values)
        initial[944] = i & 255
        report = rng.randbytes(72)
        for machine in (factory, rebuilt):
            machine.cpu.poke(CONTROLLER, bytes(initial))
            machine.cpu.poke(INPUT - 4, report)
        for name, address in GETTERS.items():
            require(factory.call(address) == rebuilt.call("sample_" + name),
                    f"Wrong {name} at sample {i}")
        require(factory.call(PUSH) == rebuilt.call("motion_push"), f"Gyro Z at {i}")
        for result in (False, True):
            if result:
                factory.call(PACK, INPUT)
                rebuilt.call("motion_pack", INPUT)
            for addr, size in ((CONTROLLER, len(initial)), (INPUT - 4, len(report))):
                require(factory.cpu.peek(addr, size) == rebuilt.cpu.peek(addr, size),
                        f"Motion {'pack' if result else 'push'} at {i}, region {addr:#x}")
        count["sample to Switch"] += 1
    return count, factory.coverage()


def trigger_updates(device):
    """Observe shared trigger bytes at every instruction up to the Home read."""
    device.transfer(packet(0x24, bytes(22) + bytes([11, 237])))
    address = CONTROLLER + 12
    device.write(address, "BB", 15, 37)
    updates = [(15, 37)]
    c = device.cpu
    c.set_reg("sp", device.call_stack)
    c.pc = device.symbols.get("gamepad_sample", 0x1E02E74)
    snapshot = device.symbols.get("sample_buttons", 0x1E02E58)
    stop = device.symbols.get("board_home_released", 0x1E03DB8)
    for _ in range(256):
        if c.pc == stop:
            return updates
        if c.pc == snapshot:
            require(updates[-1] == (0, 0), "Triggers before button scan")
            require(device.call_stack - c.get_reg("sp") == 16, "Input scan frame")
        require(c.step() == 1, "Input sampling stalled")
        value = device.read(address, "BB")
        if value != updates[-1]:
            updates.append(value)
    raise AssertionError("Home read missing")


def compare_gamepad(elf, app):
    from board_io import DISPLAY, WAKE_SAMPLES
    from led import Lights

    rng = random.Random(0x1E02E74)
    devices = Lights(app=app, queue_events=True), Lights(elf=elf, queue_events=True)
    for device in devices:
        device.start()
    counts = Counter()
    for cpu in (Board(app=app), Board(elf=elf)):
        require(trigger_updates(cpu) == [(15, 37), (0, 37), (0, 0), (11, 0), (11, 237)],
                "Trigger update order")
    counts["trigger sampling"] += 1
    masks = [1 << i for i in range(32)] + [rng.getrandbits(32) for _ in range(128)]
    for i, mask in enumerate(masks):
        sample = rng.randbytes(5) + mask.to_bytes(4, "little") + rng.randbytes(15)
        results = []
        for device in devices:
            device.pins[0] = 0 if i % 41 else 0x8000
            device.write(DISPLAY, "I", 0)
            reply = device.transaction(packet(0x24, sample))
            require(device.call(device.symbols.get("sample_buttons", 0x1E02E58)) == mask, "Mask")
            device.call(device.symbols.get("gamepad_sample", 0x1E02E74))
            state = tuple(device.load(addr, length) for addr, length in (
                (CONTROLLER, 256), (CONTROLLER + 280, 88), (CONTROLLER + 500, 16),
                (DISPLAY, 4), (WAKE_SAMPLES, 1), (device.mailbox, 80 + 768)))
            count, = device.read(device.mailbox + 56, "I")
            event = device.take_event() if count else None
            require(event == (0x40000A if i % 41 in (18, 36) else None), "Hold event")
            results.append((reply, state, event))
        require(results[0] == results[1], f"Gamepad state for {mask:#x}")
        counts["Main buttons to gamepad"] += 1
    return counts, devices[0].coverage()
