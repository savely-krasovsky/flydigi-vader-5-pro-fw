"""BR/EDR access parity, FHS packets and exchange-memory fields."""

import random

from addresses import at, size
from baseband import FRAME, LINK
from machine import require
from test_diff_exchange import EXCHANGE, setup

DEVICE = at("classic_device")
# Unaligned scratch addresses.
ADDRESS, PARITY, PACKET, GAIN = LINK + 1, LINK + 9, LINK + 17, LINK + 41
GIAC = bytes.fromhex("338b9e000000")


def sync_parity(address):
    # Direct polynomial division, moving the generator one bit at a time.
    lap = int.from_bytes(address[:3], "little")
    barker = 0x13 if lap & 0x800000 else 0x2c
    word = ((barker << 24 | lap) << 34) ^ 0x83848d96bbcc54fc
    for bit in range(63, 33, -1):
        if word & (1 << bit):
            word ^= 0x585713da9 << (bit-34)
    return word.to_bytes(5, "little")


def test_access_code(elf, app):
    pair = setup(elf, app)
    pair.windows += ((DEVICE, size("classic_device")),)
    rng = random.Random(0x9E8B33)
    addresses = (GIAC, bytes(6), b"\xff"*6, bytes.fromhex("ffff7f000000"),
                 bytes.fromhex("000080000000"), GIAC[:3] + b"\xff"*3)
    for i in range(512):
        address = addresses[i] if i < len(addresses) else rng.randbytes(6)
        device_class = rng.getrandbits(32)
        initial = rng.randbytes(size("RadioFrame"))
        for cpu in pair.both:
            cpu.store(FRAME, initial)
            cpu.store(ADDRESS, address)
            cpu.write(at("classic_device", "response"), "BB", i % 3, i & 1)
            cpu.store(PACKET, b"\x55"*20)
            cpu.write(GAIN, "B", i & 255)
        pair.call("radio_access_parity", PARITY, ADDRESS)
        pair.call("radio_fhs", ADDRESS, device_class, i & 255, PACKET)
        packet = pair.factory.load(PACKET, 20)
        parity = pair.factory.load(PARITY, 5)
        require(parity == sync_parity(address), "Sync-word polynomial remainder")
        if not i:
            require(parity == bytes.fromhex("e23a1a3302"), "General inquiry access code")
        require((int.from_bytes(packet[:5], "little") & 0x3ffffffff) ==
                int.from_bytes(parity, "little"), "34-bit parity")
        lap = (int.from_bytes(packet[4:8], "little") >> 2) & 0xffffff
        require(lap == int.from_bytes(address[:3], "little"), "FHS LAP")
        require(packet[7] >> 2 == (0x20 | (i % 3) << 2 | (i & 1)), "FHS scan fields")
        require(packet[8:11] == address[3:] and
                packet[11:14] == device_class.to_bytes(4, "little")[:3], "FHS address and class")
        require(packet[14:] == bytes([i & 7, 0, 0, 0, 0x55, 0x55]), "FHS clock and bounds")
        pair.call("radio_set_address", FRAME, ADDRESS)
        pair.call("radio_set_parity", FRAME, PARITY)
        pair.call("radio_set_format", FRAME, i >> 8, i & 255)
        pair.call("radio_set_offset", FRAME, rng.getrandbits(32))
        pair.call("radio_scan_gain", FRAME, GAIN)
        pair.call("radio_tx_pointer", FRAME, i & 1, EXCHANGE + i*64)
    for now in (0, 1, 0x7ffffff, 0xffffffff):
        for delay in (0, 1, 2, 0x8000000, 0x80000000, 0xffffffff):
            pair.call("classic_clock_add", now, delay, result=True)
    return pair.results()
