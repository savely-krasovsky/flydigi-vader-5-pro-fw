"""BR/EDR access parity, FHS packets and exchange-memory fields."""

import random

from baseband import FRAME, LINK
from diff_exchange import EXCHANGE, setup
from machine import require

DEVICE = 0x4EE0
ADDRESS, PARITY, PACKET, GAIN = LINK + 1, LINK + 9, LINK + 17, LINK + 41
GIAC = bytes.fromhex("338b9e000000")


def compare(elf, app):
    pair = setup(elf, app)
    pair.windows += ((DEVICE, 120),)
    rng = random.Random(0x9E8B33)
    for i in range(512):
        address = (GIAC, bytes(6), b"\xff"*6, rng.randbytes(6))[min(i, 3)]
        device_class = rng.getrandbits(32)
        initial = rng.randbytes(180)
        for cpu in pair.both:
            cpu.store(FRAME, initial)
            cpu.store(ADDRESS, address)
            cpu.write(DEVICE+96, "BB", i % 3, i & 1)
            cpu.store(PACKET, b"\x55"*20)
            cpu.write(GAIN, "B", i & 255)
        pair.call("radio_access_parity", 0x1E1C998, PARITY, ADDRESS)
        pair.call("radio_fhs", 0x1E23348, ADDRESS, device_class, i & 255, PACKET)
        packet = pair.factory.load(PACKET, 20)
        parity = pair.factory.load(PARITY, 5)
        if not i:
            require(parity == bytes.fromhex("e23a1a3302"), "General inquiry access code")
        require((int.from_bytes(packet[:5], "little") & 0x3ffffffff) == int.from_bytes(parity, "little"),
                "34-bit parity")
        lap = (int.from_bytes(packet[4:8], "little") >> 2) & 0xffffff
        require(lap == int.from_bytes(address[:3], "little"), "FHS LAP")
        require(packet[7] >> 2 == (0x20 | (i % 3) << 2 | (i & 1)), "FHS scan fields")
        require(packet[8:11] == address[3:] and packet[11:14] == device_class.to_bytes(4, "little")[:3],
                "FHS address and class")
        require(packet[14:] == bytes([i & 7, 0, 0, 0, 0x55, 0x55]), "FHS clock and bounds")
        pair.call("radio_set_address", 0x1E23162, FRAME, ADDRESS)
        pair.call("radio_set_parity", 0x1E23182, FRAME, PARITY)
        pair.call("radio_set_format", 0x1E2314E, FRAME, i >> 8, i & 255)
        pair.call("radio_set_offset", 0x1E21E32, FRAME, rng.getrandbits(32))
        pair.call("radio_scan_gain", 0x1E24236, FRAME, GAIN)
        pair.call("radio_tx_pointer", 0x1E233E6, FRAME, i & 1, EXCHANGE + i*64)
    for now in (0, 1, 0x7ffffff, 0xffffffff):
        for delay in (0, 1, 2, 0x8000000, 0x80000000, 0xffffffff):
            pair.call("classic_clock_add", 0x1E1CAAE, now, delay, result=True)
    return pair.results()
