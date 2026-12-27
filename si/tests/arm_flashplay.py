"""Program a Flashplay chord over LE and play it through the running Main and SI tasks."""

import sys
from pathlib import Path
from struct import pack

from arm_link import FLASHPLAY, MainLink, images
from board import CONTROLLER, packet
from diff_dongle import check_hci
from diff_flashplay import DELAY
from diff_le import RADIOS, SLOTS
from diff_le_adv import PEER
from host_radio import ATT, TX, input_notification
from machine import require
from stack_trace import CONTEXT_BYTES

A, B = 1 << 4, 1 << 5
HID = pack("<HHBH", 19, ATT, 0x1B, 23)


def checked(data):
    return data + bytes([sum(data) & 255])


def contact(slot, down, x, y):
    # Portrait rotation and the deterministic BR23 model's contact jitter.
    return pack("<BHH", slot << 2 | (3 if down else 0), 4095 - y*16 - 5, x*16 + 7)


class Flashplay:
    def __init__(self, main, source):
        self.link = link = MainLink(main, source)
        require(not link.start(FLASHPLAY, True), "Unexpected pairing reset")
        self.si = si = link.si
        self.saved = si.contents()
        self.bank = 1
        self.events = []
        self.transfers = []
        self.interrupted = []
        self.reports = []
        si.observe_call(si.symbols.get("flashplay_send_touch", 0x1E08486),
                        lambda address, *_: self.reports.append((address, si.load(address, 16))))

    def tick(self, buttons=0, motors=False):
        link = self.link
        link.elapse()
        link.controls.sample(buttons, (0, 0), None)
        response = link.poll()
        sample = pack("<5BI", 77, 128, 127, 128, 127, buttons) + bytes(15)
        require(self.si.requests[-1] == packet(0x24, sample), "Main wireless sample")
        # SI returns both levels in the SPI reply, but Main disables
        # companion rumble in Flashplay mode even when a binding is active.
        reply = link.bus.replies[-32:]
        require(reply == packet(0x24, reply[4:31]) and
                reply[12:14] == (b"\xcc\xcc" if motors else bytes(2)), "Flashplay motor bytes")
        require(response[9:12] == bytes(3), "Main ignored Flashplay feedback")
        link.controls.grips(bytes(2), (255, 0))
        events = self.si.next_frame()
        self.events.extend(events)
        return [(kind, data) for kind, data in events if kind != "led"]

    def receive(self, payload, channel=ATT):
        self.si.prepare_rx(self.bank, 2, pack("<HH", len(payload), channel) + payload)
        self.bank ^= 1
        self.si.radio_interrupt()

    def outgoing(self):
        banks = self.si.read(TX, "II")
        require(not banks[1] or banks[0], "Unexpected TX bank order")
        return [self.si.tx_payload(i) for i, pointer in enumerate(banks) if pointer]

    def complete(self):
        packets = self.outgoing()
        if not packets:
            return []
        self.transfers.extend(packets)
        self.si.complete_tx(range(len(packets)))
        self.si.radio_interrupt()
        return [(4, pack("<BBBHH", 0x13, 5, 1, 0x50, len(packets)))]

    def connect(self):
        si = self.si
        check_hci(self.tick(), 20, 1)
        require(si.read(SLOTS, "I") == (RADIOS,), "Active advertiser")
        si.prepare_connect(PEER, 1)
        si.radio_interrupt()
        require(not self.tick(), "Connection before subscription")
        response = pack("<HHB", 1, ATT, 0x13)
        update = pack("<HHBB5H", 12, 5, 0x12, 1, 8, 9, 9, 99, 600)
        for handle in (25, 41):  # HID and UART notifications
            self.receive(pack("<BHH", 0x12, handle, 1))
            require(self.tick() == [(2, pack("<HH", 0x50, 5) + response)], "CCCD response")
            require(not self.tick() and self.outgoing() ==
                    ([response, update] if handle == 25 else [response]), "One interval request")
            require(self.complete() == self.tick(), "Subscription TX completion")
            if handle == 25:
                self.receive(pack("<BBHH", 0x13, 1, 2, 1), 5)
                require(not self.tick(), "Central declined the interval request")

    def command(self, opcode, page=0, part=0, data=bytes(16), readback=None, release=False):
        si = self.si
        command = checked(bytes((opcode, page, part)) + data)
        if release:
            # A radio IRQ at gamepad_service leaves the interrupted PC
            # and RETS in a saved user context before its first instruction.
            frame = si.cpu.get_reg("sp") - CONTEXT_BYTES
            saved = si.cpu.pc, si.cpu.get_reg("rets")
            require(saved[0] == si.symbols.get("gamepad_service", 0x1E084B8) and
                    si.read(frame, "II") != saved, "Expected a fresh gamepad context")
        self.receive(b"\x52\x27\0" + command)
        if release:
            require(si.read(frame, "II") == saved, "Interrupted PC and RETS on the user stack")
        require(not self.tick() and si.read(CONTROLLER+57, "B") == (20,), "Profile mailbox")
        packets = self.outgoing()
        expected = (checked(bytes((0xBB, 0x30+page, part)) + readback)
                    if readback is not None else b"\xaa\xcc" + command[-2:])
        require(len(packets) == 1 + release and packets[-1] == input_notification(expected),
                "Profile command reply")
        if release:
            # A single contact occupies bytes 0..4 of the report. It
            # overwrites the low byte of the PC. The other seven bytes of
            # the saved addresses remain in the two unused contact slots.
            report = packets[0]
            require(report[:12] == HID + contact(0, False, 173, 87) and report[-1] == 1,
                    "Last release of the default A binding")
            require(self.reports[-1] == (frame-4, report[7:]) and
                    report[12:19] == pack("<II", *saved)[1:], "Unused contacts from IRQ context")
            self.interrupted.append(len(self.transfers))
        require(self.complete() == self.tick() and si.read(CONTROLLER+57, "B") == (0,),
                "Consume profile command and return TX credits")

    def play(self, chord):
        a = contact(0, True, 173, 87)
        b = contact(1, True, 113, 228)
        up_a = contact(0, False, 173, 87)
        up_b = contact(1, False, 113, 228)
        down = contact(0, True, 88, 100)
        up = contact(0, False, 88, 100)
        if chord:
            expected = (b"", down, down, up, up, up, b"", b"", b"")
        else:
            expected = (a, a+b, a+b, up_b, up_a+up_b, up_a+up_b, up_a, b"", b"")
        for i, buttons in enumerate((A, A | B, A | B, A, 0, 0, 0, 0, 0)):
            events = self.complete()
            require(self.tick(buttons, chord and 1 <= i <= 4) == events, "HID TX completion")
            packets = self.outgoing()
            contacts = expected[i]
            require(len(packets) == (1 if contacts else 0), f"Notification count on sample {i}")
            if contacts:
                report, = packets
                require(report.startswith(HID + contacts) and report[-1] == len(contacts)//5,
                        f"Touch coordinates on sample {i}")

    def run(self):
        self.connect()
        # Subscription consumed six of the first 30 touch attempts.
        # Stop exactly before the two remaining repeats of the A release.
        for i in range(24):
            require(not self.tick(A if i % 2 == 0 else 0) and not self.outgoing() and
                    self.si.read(DELAY, "B") == (23-i,), "Touch delay")
        # Slots 8 and 9 bind A+B to source 32 and that source to (88, 100).
        # Upload starts at wire offset 144. Readback uses RAM offset 192,
        # with the rows shifted one byte into the returned block.
        rows = bytes.fromhex("20 08 04 05 20 01 58 64")
        upload = bytes(2) + rows + bytes.fromhex("ff ff 00 00 ff ff")
        native = b"\xff" + upload[:-1]
        self.command(0x51, 1, 1, upload, release=True)
        self.command(0x5F, 1, 4, readback=native, release=True)
        self.play(False)
        self.command(0x53)
        self.command(0x55, data=bytes((1, 4, 1, 204, 0, 0)) + b"\xff"*10)
        self.play(True)
        require(self.link.bus.clocks == len(self.si.requests)*64, "Complete SPI transfers")
        require(self.si.contents() == self.saved, "A RAM profile changed NOR")
        return dict(requests=self.si.requests, replies=self.link.bus.replies, events=self.events,
                    interrupted=self.interrupted, nor=self.saved)


def compare(main, elf, app):
    main = Path(main).read_bytes()
    original, rebuilt = (Flashplay(main, source) for source in images(elf, app))
    require(original.run() == rebuilt.run(), "Flashplay SPI, HCI, LEDs and NOR")
    changed = 0
    for index, (a, b) in enumerate(zip(original.transfers, rebuilt.transfers, strict=True)):
        if index in original.interrupted:
            # Both address fragments have been checked against their own
            # saved registers. Compare every other byte, including padding.
            require(a[:12] == b[:12] and a[19:] == b[19:], "Release data and padding")
            changed += sum(x != y for x, y in zip(a[12:19], b[12:19]))
        else:
            require(a == b, f"Flashplay TX packet {index}")
    print(f"ARM Flashplay, {len(original.si.requests)} SPI requests, "
          f"{len(original.transfers)} LE packets, {changed} changed address bytes in unused contacts")


if __name__ == "__main__":
    compare(*sys.argv[1:])
