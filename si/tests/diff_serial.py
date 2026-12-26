"""Deliver serial-profile writes to the common HCI ACL dispatcher."""

from binascii import crc_hqx
from itertools import product
from struct import pack

from board import CONTROLLER, HCI_SEND
from diff_gatt import Server
from diff_le_acl import LePair
from diff_update import BASE, MAPPED, SESSION, TARGET, Download, image
from machine import require

STAGING = 0x6ed8
NOTIFY = 0x1E0F594
HEADER = 0x52


class SerialHost(Server):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.status = 0
        self.result = 0
        self.hook(self.symbols.get("att_notify_input", NOTIFY), self.notify)
        self.hook(self.symbols.get("update_submit", 0x1E103AC), self.submit)
        self.hook(self.symbols.get("update_wait", 0x1E10608), self.wait)
        self.hook(self.symbols.get("hci_command", 0x1E17C10), self.scan)

    def notify(self, address, length, *_):
        self.events.append(("notify", self.load(address, length)))
        return 0

    def submit(self, action, address, length, _):
        self.events.append(("submit", action, self.load(address, length)))
        return self.result

    def wait(self, *_):
        self.events.append(("wait",))
        return self.status

    def scan(self, command, enabled, *_):
        require(self.read(command, "H") == (0x0c1a,), "HCI scan control")
        self.events.append(("scan", enabled))


class SerialDownload(Download):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.write(0xE578, "I", HCI_SEND)
        self.hook(HCI_SEND, self.send)
        self.hook(self.symbols.get("att_notify_input", NOTIFY), self.notify)
        self.hook(self.symbols.get("task_delay", 0x1908), self.delay)

    def send(self, kind, address, length, _):
        require(kind == 2, "GATT transport")
        self.events.append(("hci", self.load(address, length)))

    def notify(self, address, length, *_):
        self.events.append(("notify", self.load(address, length)))
        return 0

    def delay(self, ticks, *_):
        self.events.append(("delay", ticks))
        if self.messages and ticks == 2:
            previous = self.call_stack
            self.call_stack = 0x21000
            self.dispatch()
            self.call_stack = previous


class SerialPair(LePair):
    def __init__(self, elf, app, model=SerialHost):
        super().__init__(elf, app, model)
        self.windows += ((STAGING, 1024),)
        for cpu in self.both:
            cpu.write(CONTROLLER+88, "B", 48)
            cpu.write(CONTROLLER+1326, "B", 4)
            cpu.write(CONTROLLER+460, "B", 1)
            cpu.write(CONTROLLER+125, "B", 86)
            cpu.write(CONTROLLER+34, "B", 1)
            cpu.store(CONTROLLER+740, b"0123456789abcdef")

    def command(self, code, data=b"", seq=0, valid=True):
        frame = bytes([HEADER, seq, code, len(data)]) + data
        if code == 5:
            frame += bytes([(sum(data)+int(not valid)) & 255])
        try:
            effects = self.receive(4, pack("<BH", 18, 14)+frame)
        except AssertionError as error:
            raise AssertionError(f"Serial {frame.hex()} {error}") from error
        require(effects[0] == ("hci", pack("<4HB", 80, 5, 1, 4, 19)), "ATT write acknowledged")
        require(effects[-1] == ("delay", 1), "Parameter negotiation delay")
        replies = [event[1] for event in effects if event[0] == "notify"]
        return replies[0] if replies else None


def compare(elf, app):
    pair = SerialPair(elf, app)
    for opcode in (0, 2, 4, 6, 8, 10, 12, 255):
        require(pair.command(opcode) is None, "Unused serial command")
    require(pair.command(3)[4:20] == b"0123456789abcdef", "Product metadata")
    for profile in range(8):
        require(pair.command(11, bytes([profile])) == bytes([HEADER, 0, 12, 16])+bytes(16), "Set profile")
        require(pair.command(9) == bytes([HEADER, 0, 10, 16, 86, profile])+bytes(14), "Read profile")
    config = pack("<IIH", 1024, 0x4567, 512)
    for error, request, pending in product((0, 1), (0, 1), (0, 1)):
        for cpu in pair.both:
            cpu.result = error
            cpu.write(CONTROLLER+96, "BB", 0, request)
            cpu.write(CONTROLLER+440, "B", pending)
        require(pair.command(1, config)[4:] == (bytes(10) if error else config), "Image start")
        require((("scan", 0) in pair.factory.events) == (request and not pending), "Scan state")

    for status, error in product((0, 1), (0, -1)):
        for cpu in pair.both:
            cpu.result, cpu.status = error, status
        for i in range(16):
            reply = pair.command(5, bytes([i])*32, i)
            if i < 15 or error:
                require(reply is None, "Deferred or rejected block")
            else:
                require(reply[1:5] == bytes([15, 6, 5, status]), "Full block")
        for valid in (False, True):
            reply = pair.command(5, b"tail", 128, valid)
            require(bool(reply) == (valid and not error), "Partial block")
        pair.command(5, bytes(32), 0, False)
        for outcome in (0, 1, 2):
            for cpu in pair.both:
                cpu.write(CONTROLLER+4, "B", outcome)
            reply = pair.command(7, b"\x11\x22\x33\x44\x55")
            require(reply[2:5] == bytes([8, 5, int(error != 0 or outcome != 1)]), "Verification")
    return pair.results()


def compare_download(elf, app):
    pair = SerialPair(elf, app, SerialDownload)
    pair.windows += ((SESSION, 176), (SESSION+196, 512), (MAPPED+TARGET-BASE, 4096))
    body = image(731)
    pair.command(3)
    config = pack("<IIH", len(body), crc_hqx(body, 0), 512)
    require(pair.command(1, config)[4:] == config, "Download begins")
    for pos in range(0, len(body), 32):
        seq = pos//32 % 16
        if pos+32 >= len(body):
            seq |= 128
        reply = pair.command(5, body[pos:pos+32], seq)
        if seq == 15 or seq & 128:
            require(reply[1:5] == bytes([seq, 6, 5, 0]), "Programmed fragment group")
        else:
            require(reply is None, "Collecting fragment")
    require(pair.command(7, bytes(5))[4] == 0, "Verified transfer")
    require(("timer", 0, 2000) in pair.factory.events, "Restart requested")
    require(pair.factory.load(MAPPED+TARGET-BASE+32, len(body)) == body, "Complete staged image")
    return pair.results()
