"""Translate relocated pointers and compare windows that moved."""

from struct import pack, pack_into
from unittest.mock import Mock

import pytest

from pointers import ALIAS, PointerBindings, moved_pointers
from test_diff_kernel import KernelPair, LinkedAddress


@pytest.fixture
def targets():
    targets = PointerBindings()
    targets.bind(64, 0x1e000c0, 0x1e00120)
    targets.bind(ALIAS + 64, 0x1e000d0, 0x1e00130)
    return targets


def test_only_complete_known_fields(targets):
    original = pack("<3I", 0x1e000c0, 0x1e000d0, 0x1e000c0)
    linked = pack("<3I", 0x1e000c0, 0x1e00130, 0x1e000c0)
    assert targets.expected(ALIAS + 60, original) == linked
    assert targets.expected(60, original[:7]) == original[:7]
    assert targets.expected(65, original[5:]) == original[5:]
    assert targets.expected(64, b"data") == b"data"
    with pytest.raises(ValueError):
        targets.bind(64, 0x1e000d0, 0x1e00120)


def test_linked_arguments_and_results(monkeypatch):
    class Echo:
        image = None

        def __init__(self, *, elf=None, app=None):
            self.handler = 0x1e00120 if elf else 0x1e000c0

        def at(self, name):
            return self.handler if name == "handler" else name

        def call(self, name, address, *, budget):
            return address

        def count_calls(self, *functions):
            pass

    pair = KernelPair("application.elf", b"", (), Echo)
    target = pair.bind_pointer(64, "handler")
    monkeypatch.setattr(pair, "check", lambda name: None)
    assert pair.call("echo", target, result=target) == target.original
    with pytest.raises(AssertionError):
        pair.call("echo", target.original, result=target)
    with pytest.raises(AssertionError):
        pair.call("echo", target, result=True)


def test_table_window_compares_both_locations():
    pair = KernelPair("application.elf", b"", (),
                      lambda **_: Mock())
    for cpu in pair.both:
        cpu.cpu.get_reg.return_value = 0
        cpu.at.side_effect = lambda address: address
    pair.factory.take_calls.return_value = 0, 0
    pair.rebuilt.take_calls.return_value = 0, 0, 0
    location = LinkedAddress(0x1e000c0, 0x1e00120)
    pair.windows = ((location, 8),)
    pair.bind_pointer(location.original, LinkedAddress(0x1e000d0, 0x1e00130))
    pair.factory.load.return_value = pack("<II", 0x1e000d0, 7)
    pair.rebuilt.load.return_value = pack("<II", 0x1e00130, 7)
    pair.check("table")
    pair.factory.load.assert_called_once_with(location.original, 8)
    pair.rebuilt.load.assert_called_once_with(location.linked, 8)
    pair.rebuilt.load.return_value = pair.factory.load.return_value
    with pytest.raises(AssertionError, match="table RAM at 0x1e000c0"):
        pair.check("table")


def test_locks_count_apart_from_those_of_the_motors():
    pair = KernelPair("application.elf", b"", (), lambda **_: Mock())
    pair.factory.take_calls.return_value = 2, 2
    for locks, unlocks, motors in ((2, 2, 0), (3, 3, 1)):
        pair.rebuilt.take_calls.return_value = locks, unlocks, motors
        pair.check_locks("both")
    for locks, unlocks, motors in ((1, 1, 0), (2, 1, 0), (3, 3, 0), (2, 2, 1)):
        pair.rebuilt.take_calls.return_value = locks, unlocks, motors
        with pytest.raises(AssertionError, match="both"):
            pair.check_locks("both")


def test_pointer_to_moved_state():
    def moved(address):
        return address + 0x100 if address == 0x7310 else address

    before = pack("<3I", 0x7310, 0x7310, 7)
    assert moved_pointers(64, before, pack("<3I", 0x7410, 5, 7), moved) == \
        pack("<3I", 0x7410, 0x7310, 7)
    # Only whole words hold pointers.
    assert moved_pointers(66, before, pack("<3I", 0x7410, 5, 7), moved) == before


def test_ram_object_boundaries_and_aliases():
    from addresses import Image

    source = Image("sample.elf")
    source.entries = {}, {"first": (64, 8), "second": (72, 8)}
    assert source.object_at(63) is None
    assert source.object_at(71) == ("first", 7)
    assert source.object_at(72) == ("second", 0)
    assert source.object_at(80) is None
    source.moves = [(64, 8, 256), (72, 8, 96)], [(96, 8, 72), (256, 8, 64)]
    for alias in (0, ALIAS):
        assert source.moved(alias + 64) == alias + 256
        assert source.origin(alias + 263) == alias + 71
        assert source.moved(alias + 72) == alias + 96
        assert source.origin(alias + 104) == alias + 104


def test_reused_pool_checks_each_remaining_byte():
    pair = KernelPair("application.elf", b"", (), lambda **_: Mock())
    pair.factory.at.return_value = pair.rebuilt.at.return_value = 64
    pair.rebuilt.image.moved.side_effect = lambda value: 0x12344 if value == 0x45678 else value

    def check(a, b):
        pair.factory.load.return_value = pack("<I", a)
        pair.rebuilt.load.return_value = pack("<I", b)
        pair.compare_pool("packet", 64, 4)

    with pytest.raises(AssertionError, match="packet pool"):
        check(0x40008, 0x10008)
    check(0x45678, 0x12344)
    check(0x40008, 0x10008)
    for changed in ((0x40008, 0x20008), (0x40008, 0x10009), (0x50008, 0x10008)):
        with pytest.raises(AssertionError, match="packet pool"):
            check(*changed)


def test_free_packet_retains_only_the_high_half_of_the_pool_pointer():
    from addresses import at, size
    from baseband import moved_pool_headers

    pool = at("le_controller", "exchange.transmit_pool")
    block = pool - at("le_controller") + size("PacketPool")
    high = pool >> 16
    cpu = Mock()
    cpu.at.side_effect = lambda address: address ^ 0x10000 if address == pool else address
    live, released = 0x5a5a5a5a, 0xa5a5a5a5

    def check(first, length, tail, last, *, moved=True, start=block):
        data = bytearray(size("LeExchange"))
        pack_into("<I8xHHII", data, start, first, length, high, tail, last)
        expected = data.copy()
        if moved:
            pack_into("<H", expected, start + 14, high ^ 1)
        assert moved_pool_headers(cpu, bytes(data)) == expected

    check(released, 84, 84, released)
    check(released, 120, 84, released)  # Coalesced.
    check(live, 84, live, released)     # Split again.
    check(0, 84, 84, released)          # Payload covered the first guard.
    check(0, 84, 80, released, moved=False)
    check(released, 84, 84, 0, moved=False)
    check(released, 84, 84, released, start=block+1, moved=False)
    check(released, 84, 84, released, start=block-4, moved=False)
    check(released, 0xfffc, 84, released, moved=False)


def test_only_the_actions_byte_retains_three_bits(si):
    from addresses import field, size
    from baseband import EXCHANGE, LBUF_ENTRY, transmit_bits

    pool = si.call("lbuf_init", EXCHANGE, 512, 4, 0)
    packet = si.call("lbuf_alloc", pool, size("TransmitPacket")) - pool
    block = size("lbuff_head")
    assert packet == block + LBUF_ENTRY.size
    actions = packet + field("TransmitPacket.actions")
    data = bytearray(si.load(pool, packet + size("TransmitPacket")))
    header = LBUF_ENTRY.unpack_from(data, block)
    assert header == (0x12345678, block, 0x23456789)
    for offset in range(len(data)):
        assert transmit_bits(data, offset) == (0xe0 if offset == actions else 0xff)
    for byte in range(block, packet):
        changed = data.copy()
        changed[byte] ^= 1
        intact = LBUF_ENTRY.unpack_from(changed, block) == header
        assert transmit_bits(changed, actions) == (0xe0 if intact else 0xff)


def test_dma_registers_do_not_translate_counts():
    from baseband import LE_PORT, register_value
    from bus import ADDRESS, COUNT, LED_SPI
    from usb import ADDRESS as usb_address, COUNT as usb_count

    cpu = Mock()
    linked, original = 0x2000, 0x3000
    cpu.origin.return_value = original
    # The same value may appear in the address and transfer count registers.
    for reg in (ADDRESS, LED_SPI + 12, *range(usb_address, usb_address + 36, 4),
                0x1CFC44, 0x1CFC88, 0x1CFC84, 0x1CFCBC,
                0x1CFC84 - LE_PORT, 0x1CFCBC - LE_PORT):
        assert register_value(cpu, reg, linked) == original
        assert register_value(cpu, reg, None) is None
    for reg in (COUNT, LED_SPI + 16, *range(usb_count, usb_address, 4), usb_address + 36,
                0x1CFC40, 0x1CFC48, 0x1CFC80, 0x1CFC80 - LE_PORT):
        assert register_value(cpu, reg, linked) == linked
