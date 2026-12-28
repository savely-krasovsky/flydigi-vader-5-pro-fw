"""Deliver serial-profile writes to the common HCI ACL dispatcher."""

from binascii import crc_hqx
from itertools import product
from struct import pack

from board import CONTROLLER, HCI_SEND
from diff_gatt import Server
from diff_le_acl import LePair, PACKET
from diff_update import BASE, MAPPED, SESSION, TARGET, Download, image
from machine import require

STAGING = 0x6ed8
NOTIFY = 0x1E0F594
HEADER = 0x52
NEXT_FRAME = PACKET+512


class SerialHost(Server):
    ordered_windows = ((CONTROLLER, 6712), (STAGING, 1024), (PACKET, 512), (NEXT_FRAME, 256))
    replace_at = None

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.status = 0
        self.result = 0
        self.hook(self.symbols.get("att_notify_input", NOTIFY), self.notify)
        self.hook(self.symbols.get("update_submit", 0x1E103AC), self.submit)
        self.hook(self.symbols.get("update_wait", 0x1E10608), self.wait)
        self.hook(self.symbols.get("hci_command", 0x1E17C10), self.scan)

    def replace(self, event):
        if self.replace_at == event:
            self.write(CONTROLLER+476, "I", NEXT_FRAME)
            self.replace_at = None

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if STAGING <= dst < STAGING+1024:
            self.replace("stage")
        return result

    def notify(self, address, length, *_):
        self.input_paused, = self.read(CONTROLLER+96, "B")
        self.events.append(("notify", self.load(address, length)))
        return 0

    def submit(self, action, address, length, _):
        self.events.append(("submit", action, self.load(address, length)))
        self.replace("submit")
        return self.result

    def wait(self, *_):
        self.events.append(("wait",))
        self.replace("wait")
        return self.status

    def scan(self, command, enabled, *_):
        require(self.read(command, "H") == (0x0c1a,), "HCI scan control")
        self.events.append(("scan", enabled))
        self.replace("scan")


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
        self.windows += ((STAGING, 1024), (NEXT_FRAME, 256))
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
    # READ_PRODUCT sends one octet beyond the 16-byte metadata. The
    # value is retained in the common reply buffer.
    for cpu in pair.both:
        cpu.write(CONTROLLER+4108+20, "B", 0xA7)
    require(pair.command(3)[4:] == b"0123456789abcdef\xa7", "Product metadata")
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

    # A full block must pass both the last checksum and the saved
    # error flag. Either failure discards the block without crediting it.
    for valid, latched in ((False, 0), (True, 1)):
        for cpu in pair.both:
            cpu.result = cpu.status = 0
            cpu.write(CONTROLLER+480, "I", 512)
        for seq in range(15):
            require(pair.command(5, bytes([seq])*32, seq) is None, "Collecting full block")
        for cpu in pair.both:
            cpu.write(CONTROLLER+484, "B", latched)
        require(pair.command(5, bytes([15])*32, 15, valid=valid) is None, "Discard full block")
        for cpu in pair.both:
            require(not any(e[0] in ("submit", "wait") for e in cpu.events), "No update transfer")
            require(cpu.read(CONTROLLER+206, "H") == (0,) and
                    cpu.read(CONTROLLER+480, "IB") == (512, 0), "Failed block accounting")
        require(pair.command(5, b"tail", 128)[1:5] == bytes([128, 6, 5, 0]), "Retry after discard")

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

    # Replace the reserved bytes just after the battery field is
    # published. The final status pass clears seven of them.
    for cpu in pair.both:
        cpu.write(CONTROLLER+4112, "B", 0)
        cpu.change = (4112, 86, CONTROLLER+4114, bytes([0xA5])*8)
    require(pair.command(9)[6:14] == bytes(7)+b"\xa5", "Profile status tail")
    require(all(cpu.change is None for cpu in pair.both), "Battery field published")

    def replace_at(event, command, data):
        frame = bytes([HEADER, 0x81, command, len(data)]) + data
        if command == 5:
            frame += bytes([sum(data) & 255])
        for cpu in pair.both:
            cpu.store(NEXT_FRAME, frame)
            cpu.replace_at = event

    # Scan control can change the request before the staging copy.
    # A change during submission only affects the acknowledgment.
    alternate = pack("<IIH", 768, 0x4321, 512)
    for event, error in product(("scan", "submit"), (0, 1)):
        for cpu in pair.both:
            cpu.result = error
            cpu.write(CONTROLLER+96, "BB", 0, 1)
            cpu.write(CONTROLLER+440, "B", 0)
        replace_at(event, 1, alternate)
        reply = pair.command(1, config)
        submitted = alternate if event == "scan" else config
        require(("submit", 1, submitted) in pair.factory.events, "Staged request before submission")
        require(reply[1] == 0x81 and reply[4:] == (bytes(10) if error else alternate),
                "Image start reply samples the request after submission")
        require(all(cpu.replace_at is None for cpu in pair.both), "Replaced image start request")

    for event in ("stage", "wait"):
        for cpu in pair.both:
            cpu.result = cpu.status = 0
            cpu.write(CONTROLLER+206, "H", 0)
        replace_at(event, 5, b"next")
        reply = pair.command(5, b"tail", 0x80)
        require(("submit", 2, b"tail") in pair.factory.events and reply[1] == 0x81,
                "Fragment submission and sequence after completion")
        expected = sum(b"next" if event == "stage" else b"tail") & 255
        require(all(cpu.replace_at is None and cpu.read(CONTROLLER+98, "B") == (expected,)
                    for cpu in pair.both), "Post-copy fragment sum")

    # A rejected verification still reports the failure while input is
    # paused. A completed verification can resume input before notifying.
    for error, outcome in product((0, 1), (0, 1, 2)):
        for cpu in pair.both:
            cpu.result = error
            cpu.write(CONTROLLER+96, "B", 1)
            cpu.write(CONTROLLER+4, "B", outcome)
        replace_at("submit", 7, b"after")
        reply = pair.command(7, b"start")
        require(reply[1] == 0x81 and reply[5:] == (bytes([1])*4 if error else b"fter"),
                "Verification reply samples the live request")
        for cpu in pair.both:
            require(cpu.replace_at is None and cpu.input_paused == int(error or outcome == 1),
                    "Input pause at verification notification")
            require(cpu.read(CONTROLLER+96, "B") == (int(not error and outcome == 1),),
                    "Input pause after verification notification")
            if error:
                require(cpu.load(CONTROLLER+4108+9, 4) == bytes([1])*4,
                        "Verification error fill beyond the transmitted data")

    # The update worker completes between the last poll and publishing
    # the status byte. The response reflects completion in that window.
    for cpu in pair.both:
        cpu.result = 0
        cpu.write(CONTROLLER+4, "B", 0)
        cpu.write(CONTROLLER+96, "B", 1)
        cpu.write(CONTROLLER+4111, "B", 0)
        cpu.change = (4111, 5, CONTROLLER+4, b"\x01")
    require(pair.command(7, b"start")[4] == 0, "Completion while assembling verification reply")
    require(all(cpu.change is None and cpu.input_paused == 1 for cpu in pair.both),
            "Late completion keeps input paused")

    # Seed the last fragment of a partial or full block. Both the saved
    # error bit and the current checksum must permit submission. The high
    # bits of the saved byte do not participate in the decision.
    data = bytes(range(32))
    flags = (False, True)
    for index, final, valid, saved in product((1, 15), flags, flags, (0, 1, 128, 129)):
        prefix = bytes([0xA5])*(index*32)
        seq = index | (128 if final else 0)
        for cpu in pair.both:
            cpu.result = cpu.status = 0
            cpu.store(STAGING, prefix)
            cpu.write(CONTROLLER+206, "H", len(prefix))
            cpu.write(CONTROLLER+480, "IB", 1024, saved)
        reply = pair.command(5, data, seq, valid)
        discard = not valid or bool(saved & 1)
        submit = not discard and (final or index == 15)
        block = prefix + data
        for cpu in pair.both:
            calls = [e for e in cpu.events if e[0] in ("submit", "wait")]
            require(calls == ([("submit", 2, block), ("wait",)] if submit else []),
                    "Fragment submission and payload")
            require(cpu.read(CONTROLLER+206, "H") == (0 if submit or discard else len(block),),
                    "Pending bytes after fragment")
            credited = 1024 + (len(block) if submit else 0)
            require(cpu.read(CONTROLLER+480, "IB") == (credited, 0 if discard else saved),
                    "Fragment accounting and retained status")
        if submit:
            require(reply is not None and reply[1:5] == bytes([seq, 6, 5, 0]),
                    "Acknowledged fragment sequence")
        else:
            require(reply is None, "No acknowledgment before submission")

    # The wait accepts completion during its 101st delay. A worker that
    # needs one more interval cannot publish a result before the response.
    for completion in (1, 100, 101, 102):
        for cpu in pair.both:
            cpu.write(CONTROLLER+4, "B", 0)
            cpu.write(CONTROLLER+96, "B", 1)
            cpu.polls = 0

            def delay(ticks, *_, cpu=cpu, deadline=completion):
                cpu.events.append(("delay", ticks))
                if ticks == 2:
                    cpu.polls += 1
                    if cpu.polls == deadline:
                        cpu.write(CONTROLLER+4, "B", 1)

            cpu.hook(cpu.symbols.get("task_delay", 0x1908), delay)
        reply = pair.command(7, b"start")
        require(reply is not None and reply[4] == int(completion > 101),
                "Verification polling deadline")
        for cpu in pair.both:
            require(cpu.polls == min(completion, 101) and cpu.input_paused == int(completion <= 101),
                    "Verification poll count and input pause")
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
