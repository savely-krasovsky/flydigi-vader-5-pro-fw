"""Known wire results, independent of the factory application."""

import pytest

from addresses import at, field
from board import BUFFER, COMPLETE, INPUT, PORTS, TX, Board, controller, packet

# Active-low A/B/C pins and PR1, PR0 in wire order.
BUTTON_PINS = [(0, 3), (0, 1), (0, 5), (0, 6), (1, 11), (1, 6), (1, 2), (1, 7),
               (1, 9), (1, 1), (1, 3), (1, 5), (3, 1), (3, 0), (2, 0), (2, 7),
               (0, 12), (1, 4), (0, 13), (0, 0), (0, 7), (2, 6), (2, 1), (1, 8),
               (0, 4), (0, 2)]
UPLOADS = [(0x31, at("board", "animation")), (0x33, at("board", "colors"))]


@pytest.fixture
def si(elf):
    return Board(elf=elf)


def test_invalid(si):
    prior = b"?" * 32
    si.store(TX, prior)
    for command in (0x20, 0x22, 0x23, 0x24, 0x31, 0x32, 0x33):
        frame = packet(command)
        for index in range(32):
            bad = bytearray(frame)
            bad[index] ^= 1
            assert si.transfer(bad) == prior
            assert si.events == []
    assert si.transfer(None) == prior
    assert si.transfer(packet(0x21)) == prior
    assert si.transfer(packet(0x23), 31) == prior
    assert si.transfer(packet(0x32, b"\x00\x00\x02")) == prior


def test_reply_gate(si):
    si.write(controller("stage"), "I", 0)
    assert si.transfer(packet(0x23, b"\x28\x72\x82")) == bytes(32)
    assert si.read(at("runtime", "main_version"), "H") == (0x7228,)
    assert si.call("frame_send", 0) == 4
    assert si.call("frame_checksum", 0) == 0
    si.store(INPUT, bytes(range(33)))
    si.call("frame_stage", INPUT, 33)
    assert si.load(TX, 33) == bytes(range(32)) + b"\0"


def test_checksum_boundaries(si):
    # Only the 29 bytes from command to the end of the payload contribute.
    for index in range(32):
        frame = bytearray([0xFF] * 32)
        frame[index] = 17
        si.store(INPUT, bytes(frame))
        assert si.call("frame_checksum", INPUT + 2) == sum(frame[2:31]) & 0xFF


def test_identity(si):
    si.model_record = bytes(range(32))
    serial = bytes(range(13))
    answer = packet(0x23, b"\x05\x36\0")
    request = packet(0x23, b"\0\0\x82" + serial)
    assert si.transfer(request) == answer
    assert si.read(at("runtime", "main_version"), "H") == (0x7121,)
    assert si.load(controller("serial"), 13) == serial
    saved = si.model_record[:16] + b"\x82" + si.model_record[17:]
    assert si.events == [("read", 21, 32), ("write", 21, saved, bytes(32))]
    assert si.transfer(request) == answer
    assert si.events == []
    si.transfer(packet(0x23, b"\x28\x72\x92"))
    assert si.call("identity_model") == 130


def test_buttons(si):
    for bit, (port, pin) in enumerate(BUTTON_PINS):
        registers = [0xFFFFFFFF] * 4
        registers[port] ^= 1 << pin
        si.pins, si.trigger = registers[:3], registers[3]
        si.call(si.report)
        assert si.read(at("main_tx", "payload[1]"), "I") == (1 << bit,)
    assert si.call("rtc_port_pr_read", 2) == (-22) & 0xFFFFFFFF


def test_live_samples(si):
    # A fresh read sees only the current button pressed. PR1 goes high
    # and PR0 goes low immediately after the first RTC read.
    def after_read(op, address, value):
        si.p33_access(op, address, value)
        if address == 0x8098:
            si.trigger = 2

    si.p33.observe = after_read
    keys = [0xFFFFFFFF ^ (1 << pin) for port, pin in BUTTON_PINS if port != 3]
    events = [("trigger", 0x8098) if port == 3 else ("input", PORTS[port])
              for port, _ in BUTTON_PINS]
    # PA8 takes priority, so there is no PA9 read when both are low.
    for contacts, expected in [(0, 1), (1, 2), (2, 1), (3, 0)]:
        si.trigger = 1
        reads = 2 if contacts & 1 else 1
        si.reads = iter(keys + [contacts << 8] * reads)
        si.call(si.report)
        assert si.events == events + [("input", PORTS[0])] * reads
        assert si.read(at("main_tx", "payload[1]"), "IB") == ((1 << len(BUTTON_PINS)) - 1, expected)


def test_exchange(si):
    si.write(controller("mode"), "B", 18)
    si.write(controller("motors"), "BB", 47, 13)
    si.write(controller("flags"), "I", 0x2080)
    si.write(controller("input_power"), "B", 1)
    si.pins[0] &= ~(1 << 8)
    data = bytes(range(24))
    report = bytes([0x11, 0, 0, 0, 0, 1, 1, 0, 47, 13])
    assert si.transfer(packet(0x24, data)) == packet(0x24, report)
    assert si.load(controller("sample"), 24) == data
    si.write(controller("link_state"), "B", 1)
    si.write(controller("flags"), "I", 0x80)
    si.call(si.report)
    assert si.read(at("main_tx", "payload"), "B") == (0x10,)
    assert si.read(at("main_tx", "payload[6]"), "B") == (2,)


def test_mode(si):
    si.write(controller("disconnect_pending"), "B", 1)
    si.write(controller("connection_handle"), "B", 0x7F)
    si.write(at("next_mode", "reserved"), "B", 0xAC)
    ack = packet(0x20, b"\1")
    assert si.transfer(packet(0x20, b"\x02\x02")) == ack
    assert si.events == [("hci", 1, bytes.fromhex("0604037f0013")), ("delay", 1),
                       ("write", 121, b"S\x13\xac\1", ack), ("reset",)]
    assert si.transfer(packet(0x20, b"\xff\xff")) == ack
    assert si.events == []
    si.transfer(packet(0x20, b"\x03"))
    assert si.events == []
    si.write(controller("flags"), "I", 0x80)
    for prior in (0, 0x36, 0x80, 0xFF):
        si.p33.regs[0xAF] = prior
        assert si.transfer(packet(0x20, b"\x03")) == ack
        assert si.events == [("boot", 2), ("and", 0xAF, 255), ("power", 0xA510, ack)]
        assert si.p33.regs[0xAF] == prior


def test_display(si):
    for model, start, charged in [(130, 1, 13), (144, 18, 19), (145, 20, 21)]:
        si.transfer(packet(0x23, bytes([0x28, 0x72, model])))
        for payload, bank in [(b"\x01\x00\x01\x04\x01", start),
                              (b"\x01\x01\x00\x24\x03", charged)]:
            si.write(controller("phase"), "I", 0)
            frame = packet(0x32, payload)
            assert si.transfer(frame) == packet(0x32, b"\1")
            assert si.read(controller("bank"), "B") == (bank,)
            assert si.read(controller("animation_mode"), "II") == (1, 1)
            assert (si.load(controller("active_pattern"), 320)
                    == si.load(at("patterns", f"[{bank}]"), 320))
            si.write(controller("animation_tick"), "H", 17)
            assert si.read(at("board", "display_enabled"), "I") == (payload[2],)
            si.write(at("board", "display_enabled"), "I", 1 - payload[2])
            assert si.transfer(frame) == packet(0x32, b"\1")
            assert si.read(at("board", "display_enabled"), "I") == (1 - payload[2],)
            assert si.read(controller("animation_tick"), "H") == (17,)
            assert si.events == []


def test_upload_rejection(si):
    # An unconfigured transfer leaves the cursor alone. Once the port is
    # configured, a malformed chunk cancels the partial upload.
    slot = at("board", "animation")
    si.store(INPUT, bytes([3, 4, 0]))
    for buffer, callback, chunk in [(0, COMPLETE, INPUT), (BUFFER, 0, INPUT),
                                    (BUFFER, COMPLETE, 0), (BUFFER, COMPLETE, INPUT)]:
        si.write(slot, "IHBBHHI", buffer, 400, 3, 0, 72, 0, callback)
        assert si.call("upload_append", slot, chunk) == 1
        expected = (0, 0) if buffer and callback and chunk else (3, 72)
        assert si.read(slot + field("Upload.next"), "BxH") == expected
        assert si.events == []
    assert si.call("upload_append", 0, INPUT) == 1


def test_upload_status(si):
    si.hook("upload_append", lambda *_: status)
    for command in (0x31, 0x33):
        request = packet(command, bytes([7, 8, 1, 42]))
        for status in (0, 1, 2, 3, 4, 0x102, 0x103):
            index = 7 if status in (2, 3) else 0xFF
            assert si.transfer(request) == packet(command, bytes([index]))


def test_upload_reply_fields(si):
    for command, slot in UPLOADS:
        # A synthetic destination rewrites the command and index in RX.
        # Only the new index reaches the reply.
        si.write(slot, "IHBBHHI", INPUT+2, 3, 0, 0, 0, 0, COMPLETE)
        frame = packet(command, bytes([0, 1, 3, 0x21, 32, 42]))
        assert si.transfer(frame) == packet(command, bytes([42]))
        assert si.events[0][:2] == ("complete", bytes([0x21, 32, 42]))


def test_upload(si):
    for command, slot in UPLOADS:
        si.write(slot, "IHBBHHI", BUFFER, 25, 0, 0, 0, 0, COMPLETE)
        first = packet(command, b"\x00\x04\x18" + bytes(range(24)))
        last = packet(command, b"\x01\x02\x01\x18")
        assert si.transfer(last) == packet(command, b"\xff")
        assert si.transfer(first) == packet(command, b"\0")
        assert si.events == []
        assert si.transfer(last) == packet(command, b"\1")
        assert si.events[0][:2] == ("complete", bytes(range(25)))
        assert si.read(slot + field("Upload.next"), "BxH") == (0, 0)
