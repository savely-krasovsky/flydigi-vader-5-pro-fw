"""Controller byte order, standard library interoperability and ATT replies."""

import hashlib
from struct import pack

import pytest

from addresses import at, field
from kernel import seed_scheduler
from memory import Stacks

DATA = 0x18000


def test_reverse(si):
    for size in (0, 1, 2, 3, 6, 16, 24, 32, 255):
        data = bytes(range(size))
        si.store(DATA, b"[" + data + b"]")
        si.call("endian_change", DATA + 1, size)
        assert si.load(DATA, size + 2) == b"[" + data[::-1] + b"]"


def test_radio_offsets(si):
    base = si.at("le_controller")
    assert base % 4 == 0
    count = at("le_controller", "active_slots")
    si.write(count, "B", 2)
    for slot in (0, 1):
        radio = si.call("le_radio_alloc")
        assert radio == si.at(at("le_controller", f"exchange.radios[{slot}]"))
        si.call("le_attach", slot, radio)
        assert si.read(base + 2*slot, "H") == (0x8000 | (radio - base),)
    assert si.read(base + 4, "6H") == (0,) * 6
    assert si.read(count, "B") == (2,)


def test_sdk(si):
    output = DATA + 512
    for n in (0, 1, 3, 55, 56, 57, 63, 64, 65, 119, 120, 127, 128, 256):
        message = bytes(range(n))
        si.store(DATA, message)
        si.store(output - 1, b"[" + bytes(32) + b"]")
        si.call("sha256Compute", DATA, n, output, budget=50000)
        assert si.load(output - 1, 34) == b"[" + hashlib.sha256(message).digest() + b"]"


def test_classic_uses_receive_pool(elf):
    # Start both allocators so an SDK that uses the heap can finish the call.
    si = Stacks(elf=elf)
    si.start_stacks()
    seed_scheduler(si)
    si.call("bulk_start")
    contents = bytes(range(128))
    si.store(DATA, contents)
    si.count_calls("malloc", "free")
    si.call("function_E1", DATA, DATA + 16, DATA + 32, DATA + 64, budget=150000)
    output = si.load(DATA + 64, 16)
    assert output != contents[64:80]
    assert si.load(DATA, 64) == contents[:64]
    assert si.load(DATA + 80, 48) == contents[80:]
    assert si.take_calls() == (0, 0), "Classic used the system heap"
    assert si.read(at("acl_rx_pool") + field("lbuff_head.last_addr"), "I") != (0,)
    assert si.call("lbuf_free_space", at("acl_rx_pool")) == 12216


def test_fields(si):
    args, block, out = DATA + 64, DATA + 128, DATA + 161
    si.store(block, bytes(range(16)))
    for fmt, words, expected, size in (
            ("1H3", (0x101, 0x1234, 0xCDEF12), bytes.fromhex("01341212efcd"), 6),
            ("LB", (4, block), bytes(range(4)), 4),
            ("L1B", (2, 0xFE, block+3), bytes.fromhex("fe0304"), 3),
            ("lHB", (3, 0x1234, block+8), bytes.fromhex("03341208090a"), 6),
            ("AlB", (block, 3, block+8), bytes.fromhex("0001020304050308090a"), 10),
            ("C002c03", (block, block+8), bytes.fromhex("000108090a"), 5),
            ("1b03", (1, 2, 3, 4), bytes((1, 2, 3, 4)), 3)):
        si.store(DATA, fmt.encode() + b"\0")
        si.write(args, "I"*len(words), *words)
        si.store(out-1, b"[" + bytes(len(expected)) + b"]")
        assert si.call("packet_size", DATA, args) == size
        assert si.call("packet_encode", out, DATA, args) == len(expected)
        assert si.load(out-1, len(expected)+2) == b"[" + expected + b"]"


@pytest.mark.parametrize("offset, expected, complete", [
    (195, b"\x0d\xc0", 1),  # End Collection
    (196, b"\x0d", 1),      # Empty fragment at the end of the value
    (197, b"\x01\x0c\x15\x00\x07", 0),  # Invalid Offset
    (0xffff, b"\x01\x0c\x15\x00\x07", 0),
])
def test_read_blob_boundary(si, offset, expected, complete):
    replies = []
    si.hook("hci_send_acl", lambda data, size, *_: replies.append(si.load(data, size)))
    packet = pack("<4HBHH", 0x50, 9, 5, 4, 12, 21, offset)
    si.store(DATA, packet)
    si.call("host_acl", DATA, len(packet))
    header = pack("<4H", 0x50, len(expected)+4, len(expected), 4)
    assert replies == [header + expected]
    assert si.read(at("host_state", "control"), "B") == (complete,)
