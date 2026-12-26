"""Known wire results, independent of the factory application."""

import unittest

from board import BOARD, BUFFER, COMPLETE, CONTROLLER, INPUT, MODE, PORTS, TX, Board, packet
from machine import ELF

# Active-low A/B/C pins and PR1, PR0 in wire order.
BUTTON_PINS = [(0, 3), (0, 1), (0, 5), (0, 6), (1, 11), (1, 6), (1, 2), (1, 7),
               (1, 9), (1, 1), (1, 3), (1, 5), (3, 1), (3, 0), (2, 0), (2, 7),
               (0, 12), (1, 4), (0, 13), (0, 0), (0, 7), (2, 6), (2, 1), (1, 8),
               (0, 4), (0, 2)]


class LinkTests(unittest.TestCase):
    def setUp(self):
        self.si = Board(elf=ELF)

    def test_invalid(self):
        si = self.si
        prior = b"?" * 32
        si.cpu.poke(TX, prior)
        for command in (0x20, 0x22, 0x23, 0x24, 0x31, 0x32, 0x33):
            frame = packet(command)
            for index in range(32):
                bad = bytearray(frame)
                bad[index] ^= 1
                self.assertEqual(si.transfer(bad), prior)
                self.assertEqual(si.events, [])
        self.assertEqual(si.transfer(None), prior)
        self.assertEqual(si.transfer(packet(0x21)), prior)
        self.assertEqual(si.transfer(packet(0x23), 31), prior)
        self.assertEqual(si.transfer(packet(0x32, b"\x00\x00\x02")), prior)

    def test_reply_gate(self):
        si = self.si
        si.write(CONTROLLER + 276, "I", 0)
        self.assertEqual(si.transfer(packet(0x23, b"\x28\x72\x82")), bytes(32))
        self.assertEqual(si.read(BOARD + 4, "H"), (0x7228,))
        self.assertEqual(si.call("frame_send", 0), 4)
        self.assertEqual(si.call("frame_checksum", 0), 0)
        si.cpu.poke(INPUT, bytes(range(33)))
        si.call("frame_stage", INPUT, 33)
        self.assertEqual(si.cpu.peek(TX, 33), bytes(range(32)) + b"\0")

    def test_checksum_boundaries(self):
        # Only the 29 bytes from command to the end of the payload contribute.
        for index in range(32):
            frame = bytearray([0xFF] * 32)
            frame[index] = 17
            self.si.cpu.poke(INPUT, bytes(frame))
            self.assertEqual(self.si.call("frame_checksum", INPUT + 2), sum(frame[2:31]) & 0xFF)

    def test_identity(self):
        si = self.si
        si.model_record = bytes(range(32))
        serial = bytes(range(13))
        answer = packet(0x23, b"\x05\x36\0")
        request = packet(0x23, b"\0\0\x82" + serial)
        self.assertEqual(si.transfer(request), answer)
        self.assertEqual(si.read(BOARD + 4, "H"), (0x7121,))
        self.assertEqual(si.cpu.peek(CONTROLLER + 682, 13), serial)
        saved = si.model_record[:16] + b"\x82" + si.model_record[17:]
        self.assertEqual(si.events, [("read", 21, 32), ("write", 21, saved, bytes(32))])
        self.assertEqual(si.transfer(request), answer)
        self.assertEqual(si.events, [])
        si.transfer(packet(0x23, b"\x28\x72\x92"))
        self.assertEqual(si.call("identity_model"), 130)

    def test_buttons(self):
        si = self.si
        for bit, (port, pin) in enumerate(BUTTON_PINS):
            registers = [0xFFFFFFFF] * 4
            registers[port] ^= 1 << pin
            si.pins, si.trigger = registers[:3], registers[3]
            si.call(si.report)
            self.assertEqual(si.read(TX + 5, "I"), (1 << bit,))
        self.assertEqual(si.call("buttons_trigger", 2), (-22) & 0xFFFFFFFF)

    def test_live_samples(self):
        si = self.si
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
            self.assertEqual(si.events, events + [("input", PORTS[0])] * reads)
            self.assertEqual(si.read(TX + 5, "IB"), ((1 << len(BUTTON_PINS)) - 1, expected))

    def test_exchange(self):
        si = self.si
        si.write(CONTROLLER + 92, "B", 18)
        si.write(CONTROLLER + 58, "BB", 47, 13)
        si.write(CONTROLLER + 328, "I", 0x2080)
        si.write(CONTROLLER + 348, "B", 1)
        si.pins[0] &= ~(1 << 8)
        data = bytes(range(24))
        report = bytes([0x11, 0, 0, 0, 0, 1, 1, 0, 47, 13])
        self.assertEqual(si.transfer(packet(0x24, data)), packet(0x24, report))
        self.assertEqual(si.cpu.peek(CONTROLLER + 944, 24), data)
        si.write(CONTROLLER + 224, "B", 1)
        si.write(CONTROLLER + 328, "I", 0x80)
        si.call(si.report)
        self.assertEqual(si.read(TX + 4, "B"), (0x10,))
        self.assertEqual(si.read(TX + 10, "B"), (2,))

    def test_mode(self):
        si = self.si
        si.write(CONTROLLER + 440, "B", 1)
        si.write(CONTROLLER + 88, "B", 0x7F)
        si.write(MODE + 2, "B", 0xAC)
        ack = packet(0x20, b"\1")
        self.assertEqual(si.transfer(packet(0x20, b"\x02\x02")), ack)
        self.assertEqual(si.events, [("hci", 1, bytes.fromhex("0604037f0013")), ("delay", 1),
                                     ("write", 121, b"S\x13\xac\1", ack), ("reset",)])
        self.assertEqual(si.transfer(packet(0x20, b"\xff\xff")), ack)
        self.assertEqual(si.events, [])
        si.transfer(packet(0x20, b"\x03"))
        self.assertEqual(si.events, [])
        si.write(CONTROLLER + 328, "I", 0x80)
        for prior in (0, 0x36, 0x80, 0xFF):
            si.p33.regs[0xAF] = prior
            self.assertEqual(si.transfer(packet(0x20, b"\x03")), ack)
            self.assertEqual(si.events, [("boot", 2), ("and", 0xAF, 255), ("power", 0xA510, ack)])
            self.assertEqual(si.p33.regs[0xAF], prior)

    def test_display(self):
        si = self.si
        for model, start, charged in [(130, 1, 13), (144, 18, 19), (145, 20, 21)]:
            si.transfer(packet(0x23, bytes([0x28, 0x72, model])))
            for payload, bank in [(b"\x01\x00\x01\x04\x01", start),
                                  (b"\x01\x01\x00\x24\x03", charged)]:
                si.write(CONTROLLER + 1964, "I", 0)
                frame = packet(0x32, payload)
                self.assertEqual(si.transfer(frame), packet(0x32, b"\1"))
                self.assertEqual(si.read(CONTROLLER + 9, "B"), (bank,))
                self.assertEqual(si.read(CONTROLLER + 1960, "II"), (1, 1))
                self.assertEqual(si.cpu.peek(CONTROLLER + 4677, 320),
                                 si.cpu.peek(si.symbols["patterns"] + bank * 320, 320))
                si.write(CONTROLLER + 134, "H", 17)
                self.assertEqual(si.read(BOARD + 96, "I"), (payload[2],))
                si.write(BOARD + 96, "I", 1 - payload[2])
                self.assertEqual(si.transfer(frame), packet(0x32, b"\1"))
                self.assertEqual(si.read(BOARD + 96, "I"), (1 - payload[2],))
                self.assertEqual(si.read(CONTROLLER + 134, "H"), (17,))
                self.assertEqual(si.events, [])

    def test_upload_rejection(self):
        # An unconfigured transfer leaves the cursor alone. Once the port is
        # configured, a malformed chunk cancels the partial upload.
        si = self.si
        slot = BOARD + 60
        si.cpu.poke(INPUT, bytes([3, 4, 0]))
        for buffer, callback, chunk in [(0, COMPLETE, INPUT), (BUFFER, 0, INPUT),
                                        (BUFFER, COMPLETE, 0), (BUFFER, COMPLETE, INPUT)]:
            si.write(slot, "IHBBHHI", buffer, 400, 3, 0, 72, 0, callback)
            self.assertEqual(si.call("upload_append", slot, chunk), 1)
            expected = (0, 0) if buffer and callback and chunk else (3, 72)
            self.assertEqual(si.read(slot + 6, "BxH"), expected)
            self.assertEqual(si.events, [])
        self.assertEqual(si.call("upload_append", 0, INPUT), 1)

    def test_upload_status(self):
        si = self.si
        si.hook(si.symbols["upload_append"], lambda *_: status)
        for command in (0x31, 0x33):
            request = packet(command, bytes([7, 8, 1, 42]))
            for status in (0, 1, 2, 3, 4, 0x102, 0x103):
                index = 7 if status in (2, 3) else 0xFF
                self.assertEqual(si.transfer(request), packet(command, bytes([index])))

    def test_upload_reply_fields(self):
        si = self.si
        for command, slot in [(0x31, 60), (0x33, 76)]:
            # A synthetic destination rewrites the command and index in RX.
            # Only the new index reaches the reply.
            si.write(BOARD + slot, "IHBBHHI", INPUT+2, 3, 0, 0, 0, 0, COMPLETE)
            frame = packet(command, bytes([0, 1, 3, 0x21, 32, 42]))
            self.assertEqual(si.transfer(frame), packet(command, bytes([42])))
            self.assertEqual(si.events[0][:2], ("complete", bytes([0x21, 32, 42])))

    def test_upload(self):
        si = self.si
        for command, slot in [(0x31, 60), (0x33, 76)]:
            si.write(BOARD + slot, "IHBBHHI", BUFFER, 25, 0, 0, 0, 0, COMPLETE)
            first = packet(command, b"\x00\x04\x18" + bytes(range(24)))
            last = packet(command, b"\x01\x02\x01\x18")
            self.assertEqual(si.transfer(last), packet(command, b"\xff"))
            self.assertEqual(si.transfer(first), packet(command, b"\0"))
            self.assertEqual(si.events, [])
            self.assertEqual(si.transfer(last), packet(command, b"\1"))
            self.assertEqual(si.events[0][:2], ("complete", bytes(range(25))))
            self.assertEqual(si.read(BOARD + slot + 6, "BxH"), (0, 0))


if __name__ == "__main__":
    unittest.main()
