"""Sample getters, IMU shift and Switch packing with identical random histories."""

import random
import struct
from collections import Counter

from board import CONTROLLER, INPUT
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
