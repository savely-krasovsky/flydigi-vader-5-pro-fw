"""Decode over-the-air FHS fields and schedule the page scan reply."""

from itertools import product
from random import Random

from addresses import field, size
from machine import require
from test_diff_classic_clock import CLOCK
from test_diff_discovery import ALARM, DATA, PAGE_SCAN, setup
from test_diff_exchange import FRAMES, radio_frame
from test_diff_kernel import KernelPair

RESULT = DATA + 32


def test_discovery_rx(elf, app):
    pair = KernelPair(elf, app, ((DATA, 64), (FRAMES, size("RadioFrame"))))
    rng = Random(88)
    for bit in range(1024):
        raw = bit | rng.randrange(64) << 10
        for cpu in pair.both:
            cpu.write(radio_frame("rx_bit"), "H", raw)
        sampled = pair.call("discovery_sync_bit", FRAMES, result=True)
        edge = -224 if bit < 88 else 88 if bit < 400 else 400
        require(sampled == bit and pair.factory.read(radio_frame("bit_offset"), "H") == (bit-edge,),
                "FHS phase")

    for packet in [bytes(18), bytes([255])*18, *(rng.randbytes(18) for _ in range(256))]:
        for cpu in pair.both:
            cpu.store(DATA+1, packet)
            cpu.store(RESULT, b"\xa5"*size("FhsInfo"))
        result = pair.call("discovery_read_fhs", RESULT, DATA+1, result=True)
        bits = int.from_bytes(packet, "little")
        address = ((bits >> 34) & 0xffffff).to_bytes(3, "little") + packet[8:11]
        require(result == RESULT and pair.factory.load(result + field("FhsInfo.peer.address"), 6) ==
                address, "FHS address")
        require(pair.factory.load(result + field("FhsInfo.peer.parity"), 5) ==
                (bits & ((1 << 34)-1)).to_bytes(5, "little"),
                "FHS parity")
        require(pair.factory.read(result, "BBBB") == (bits >> 60 & 3, bits >> 58 & 1,
                                                       bits >> 112 & 7, 0xa5), "FHS fields")
        require(pair.factory.read(result + field("FhsInfo.peer.clock"), "III") ==
                ((bits >> 115 & 0x3ffffff)*2,
                                                         0xa5a5a5a5, bits >> 88 & 0xffffff),
                "FHS clock and class")
    return pair.results()


def test_scan(elf, app):
    pair = setup(elf, app)
    pair.call("radio_start_page_scan")
    scan, = pair.factory.read(PAGE_SCAN, "I")
    frame, = pair.factory.read(scan + field("PageScan.frame"), "I")
    for toggle, previous, bit in product((0, 1, 254, 255), (0, 87, 88, 399, 400),
                                         (0, 87, 100, 101, 102, 624)):
        bank = toggle & 1
        for cpu in pair.both:
            cpu.write(scan + field("PageScan.rx_bit"), "H", previous)
            cpu.write(scan + field("PageScan.remote.peer.clock_offset"), "I", 42)
            cpu.write(frame + field("RadioFrame.rx_toggle"), "BB", 1, toggle)
            cpu.write(frame + field("RadioFrame.rx_status"), "HH", 0x4001, 0x0020)
            cpu.write(frame + field("RadioFrame.rx_bit"), "H", 0xfc00 | bit)
            cpu.regs[CLOCK] = 119
        pair.call("discovery_accept_page")
        delta = bit - 101
        require(pair.factory.read(frame + field("RadioFrame.rx_toggle"), "BB") == (0, toggle),
                "Reset only the RX toggle")
        require(pair.factory.read(frame + field("RadioFrame.rx_status"), "HH") == (0x4081, 0x00a0),
                "Arm both RX banks")
        require(pair.factory.read(frame + field("RadioFrame.bit_offset"), "H") == (delta % 625,),
                "Sub-slot phase")
        require(pair.factory.read(scan + field("PageScan.bit_offset"), "h") == (delta,),
                "Page response phase")
        require(pair.factory.read(scan + field("PageScan.remote.peer.clock_offset"), "I") ==
                (42 + (delta < 0 and previous >= 88),),
                "Page clock borrow")
        require(pair.factory.read(frame + field("RadioFrame.link_control") + bank*2, "H") ==
                (0x4010,), "Page response bank")
        require(pair.factory.read(frame + field("RadioFrame.tx_header") + bank*2, "H") == (2,),
                "FHS response header")
        require(pair.factory.regs[ALARM] == 169, "Page response timeout")
    return pair.results()
