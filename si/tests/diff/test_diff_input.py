"""Sample getters, IMU shift and Switch packing with identical random histories."""

import random
import struct
from collections import Counter

from addresses import field, size
from board import CONTROLLER, INPUT, Board, controller, packet
from board_io import DISPLAY, WAKE_SAMPLES
from led import Lights
from machine import Machine, RETURN, require

SAMPLES = ("battery", "lx", "ly", "rx", "ry", "gyro_x", "gyro_y", "gyro_z",
           "accel_x", "accel_y", "accel_z", "lt", "rt")


def replace_motion_frame(device, split):
    """Replace Main's six IMU words after a prefix of the SI readings."""
    names = ("accel_x", "accel_y", "accel_z", "gyro_x", "gyro_y", "gyro_z")
    getters = tuple(device.symbols["sample_" + name] for name in names)
    address = controller("sample.gyro")
    device.write(address, "6h", 4, -5, 6, 1, -2, 3)
    cpu = device.cpu
    for target in getters:
        cpu.add_breakpoint(target)
    cpu.pc = device.symbols["motion_push"]
    cpu.set_reg("sp", device.call_stack)
    cpu.set_reg("rets", RETURN)
    device.terminated = False
    for index, target in enumerate(getters):
        device.resume(cpu.pc, 500, getters)
        require(cpu.pc == target, "IMU access order")
        if index == split:
            device.write(address, "6h", 14, -15, 16, 11, -12, 13)
    device.resume(cpu.pc, 500)
    for target in getters:
        cpu.del_breakpoint(target)
    device.call("motion_pack", INPUT)
    expected = tuple(i + (0 if i <= split else 10) for i in range(1, 7))
    require(device.read(INPUT + 23 + 24, "6h") == expected, f"Mixed IMU frame at {split}")
    require(device.read(controller("motion"), "5h") == tuple(expected[i] for i in (0, 2, 3, 1, 4)),
            "Motion cache order")


def test_input(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    rng = random.Random(0x1E0499E)
    count = Counter()
    edges = (0x8000, 0, 0x7FFF, 0xFFFF, 0xFF, 1)
    for i in range(512):
        initial = bytearray(rng.randbytes(1344))
        if i < len(edges):
            values = edges[i:] + edges[:i]
            struct.pack_into("<6H", initial, field("Controller.sample.gyro"), *values)
        initial[field("Controller.sample.percent")] = i & 255
        report = rng.randbytes(72)
        for machine in (factory, rebuilt):
            machine.store(CONTROLLER, bytes(initial))
            machine.store(INPUT - 4, report)
        for name in SAMPLES:
            require(factory.call("sample_" + name) == rebuilt.call("sample_" + name),
                    f"Wrong {name} at sample {i}")
        require(factory.call("motion_push") == rebuilt.call("motion_push"), f"Gyro Z at {i}")
        for result in (False, True):
            if result:
                factory.call("motion_pack", INPUT)
                rebuilt.call("motion_pack", INPUT)
            for addr, length in ((CONTROLLER, len(initial)), (INPUT - 4, len(report))):
                require(factory.load(addr, length) == rebuilt.load(addr, length),
                        f"Motion {'pack' if result else 'push'} at {i}, region {addr:#x}")
        count["sample to Switch"] += 1
    for split in range(7):
        for device in (factory, rebuilt):
            replace_motion_frame(device, split)
        require(factory.load(INPUT, 64) == rebuilt.load(INPUT, 64), "All three IMU samples")
        count["IMU frame changes"] += 1
    return count, factory.coverage()


def trigger_updates(device):
    """Observe shared trigger bytes at every instruction up to the Home read."""
    device.transfer(packet(0x24, bytes(22) + bytes([11, 237])))
    address = controller("lt")
    device.write(address, "BB", 15, 37)
    updates = [(15, 37)]
    c = device.cpu
    c.set_reg("sp", device.call_stack)
    c.pc = device.symbols["gamepad_sample"]
    snapshot = device.symbols["sample_buttons"]
    stop = device.symbols["board_home_released"]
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


def test_gamepad(elf, app):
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
            require(device.call("sample_buttons") == mask, "Mask")
            device.call("gamepad_sample")
            state = tuple(device.load(addr, length) for addr, length in (
                (CONTROLLER, 256), (controller("bank_pending"), 88),
                (controller("pending_mode"), 16), (DISPLAY, 4), (WAKE_SAMPLES, 1),
                (device.mailbox, size("Queue") + 768)))
            count, = device.read(device.mailbox + field("Queue.count"), "I")
            event = device.take_event() if count else None
            require(event == (0x40000A if i % 41 in (18, 36) else None), "Hold event")
            results.append((reply, state, event))
        require(results[0] == results[1], f"Gamepad state for {mask:#x}")
        counts["Main buttons to gamepad"] += 1
    return counts, devices[0].coverage()
