"""Route host output from the EP1 OUT interrupt to the inbox and EP1 IN."""

from itertools import product
from random import Random
from struct import pack_into

from board import CONTROLLER, HCI_SEND
from diff_endpoint import BUFFER, RX, STATE, Endpoint
from diff_usb import UsbCallbacks, UsbPair
from machine import require

DMA = 0x11B08
REPLY = CONTROLLER + 1692
PRIOR_REPORT = bytes(range(64))


class Hid(Endpoint):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.auto_ack = True
        self.replace_request = False
        self.first_color_write = None
        self.records = {122: bytes(192), 125: bytes(16)}
        self.hook(self.symbols.get("records_read", 0x1E29A7E), self.read_record)
        self.hook(self.symbols.get("records_write", 0x1E29B48), self.write_record)
        self.hook(self.symbols.get("task_delay", 0x1908),
                  lambda ticks, *_: self.events.append(("delay", ticks)))
        self.hook(HCI_SEND, self.hci)
        self.write(0xE578, "I", HCI_SEND)

    def hci(self, kind, src, size, _):
        self.events.append(("hci", kind, self.load(src, size)))

    def read_record(self, key, dst, size, _):
        self.events.append(("read", key, size))
        self.store(dst, self.records[key])
        if self.replace_request:
            self.store(CONTROLLER + 1436, b"\x00" * 5)
        return size

    def run(self, count):
        # Observe the first change to the shared header without relying on instruction addresses.
        if not self.replace_request or self.first_color_write is not None:
            return super().run(count)
        ran = super().run(1)
        header = self.load(REPLY, 5)
        if header != PRIOR_REPORT[:5]:
            self.first_color_write = header
        return ran

    def write_record(self, key, src, size, _):
        require(key == 125 and size == 16, "Color record")
        record = self.load(src, size)
        self.events.append(("write", key, record))
        self.records[key] = record
        return size


def compare(elf, app):
    pair = UsbPair(elf, app, ((CONTROLLER, 6712), (STATE, 512), (DMA, 68), (0x72D8, 2)), Hid)
    for cpu in pair.both:
        cpu.write(CONTROLLER+384, "I", STATE)
    pair.call("usb_open_endpoint", 0x1E00C7E, 129, 3, 0, BUFFER)
    pair.call("usb_open_endpoint", 0x1E00C7E, 1, 3, 1, DMA)
    rng = Random(0x1E06F48)
    a, b = pair.both

    def receive(packet):
        for cpu in pair.both:
            cpu.store(DMA, packet)
            cpu.usb[1, RX] = int(bool(packet))
            cpu.usb[1, RX+1], cpu.usb[1, RX+2], cpu.usb[1, RX+3] = 0, len(packet), 0
        pair.call("hid_receive", 0x1E0033E, 0, 1)

    def process():
        for cpu in pair.both:
            cpu.packets.clear()
        pair.call("hid_process", 0x1E06F48, budget=30000)
        require(a.packets == b.packets, "HID IN packets")
        return a.packets

    for ready, bank, size in product(range(4), (0, 1), (0, 1, 4, 8, 63, 64)):
        for cpu in pair.both:
            cpu.write(CONTROLLER, "BB", ready, bank)
        receive(rng.randbytes(size))
        target = bank if ready else 0
        require(a.read(CONTROLLER, "BB") == (ready | 1 << target, 1-target), "Publish RX bank")
    for mode, ready, suspended, link, request in product(
            (10, 11, 18), (0, 1, 2, 3, 4), (0, 1), (0, 1),
            (b"\x00\x08", b"\x01", b"\x02", b"\x10", b"\x80\x01", b"\x80\x02",
             b"\x80\x03", b"\x80\x04", b"\x80\x05", b"\x80\xff")):
        state = bytearray(rng.randbytes(6712))
        state[0], state[92], state[96], state[224] = ready, mode, suspended, link
        state[312], state[440], state[520], state[528] = 0, 0, 1, rng.randrange(2)
        pack_into("<I", state, 384, STATE)
        for offset in (1436, 2732, 2796):
            state[offset:offset+len(request)] = request
            state[offset+10] = 0x30
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        process()

    for command in (1, 2, 3, 6, 8, 16, 17, 0x21, 0x22, 0x30, 0x40, 0x43, 0x48, 0xff):
        state = bytearray(6712)
        state[92], state[224], state[440] = 18, 1, 1
        pack_into("<I", state, 384, STATE)
        state[644:650] = rng.randbytes(6)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        receive(b"\x80\x01")
        receive(b"\x80\x02")
        require(process()[0][:10] == b"\x81\x01\x00\x03"+state[644:650], "Address response")
        require(process() == [b"\x81\x02"+bytes(62)], "Second bank handshake")
        args = b"\x50\x60\0\0\x0d" if command in (16, 17) else bytes(5)
        receive((b"\x01"+bytes(9)+bytes([command])+args).ljust(64, b"\0"))
        packets = process()
        if command == 6:
            require(len(packets) == 2 and packets[-1] == b"\x81\x03"+bytes(62), "Sleep reply")
        elif command == 0x43:
            require(not packets, "No IMU read response")
        else:
            require(len(packets) == 1 and packets[0][14] == command, "Subcommand reply")

    for enabled in (False, True):
        for cpu in pair.both:
            cpu.write(CONTROLLER+328, "I", enabled << 15)
        colors = rng.randbytes(13)
        receive(b"\x55\xaa\xa0\x60\x50" + colors)
        # The caller saves five words above the 16-byte color record.
        # Bytes 14 and 15 of that record keep their previous stack values.
        stack = rng.randbytes(64)
        for cpu in pair.both:
            cpu.store(cpu.call_stack - len(stack), stack)
        process()
        if enabled:
            expected = b"\x35" + colors + stack[-22:-20]
            require(a.records[125] == b.records[125] == expected, "Color record stack tail")
        receive(b"\x55\xaa\xa1\x60\x50")
        for cpu in pair.both:
            cpu.store(REPLY, PRIOR_REPORT)
            cpu.first_color_write = None
            cpu.replace_request = True
        packets = process()
        for cpu in pair.both:
            cpu.replace_request = False
            initial = b"\x55" + PRIOR_REPORT[1:5] if enabled else None
            require(cpu.first_color_write == initial, "Separate color report ID store")
        require(bool(packets) == enabled, "Vendor session gate")
        if enabled:
            expected = b"\x55\xaa\xa0\x60\x50" + colors + PRIOR_REPORT[18:]
            require(packets[0] == expected, "Color readback and preserved report tail")
    for command in (0xa0, 0xa1, 0xa2):
        for address in (b"\x60\x51", b"\x61\x50", b"\x50\x60"):
            receive(b"\x55\xaa" + bytes([command]) + address + rng.randbytes(13))
            require(not process(), "Unknown vendor color request")
            require(not a.events and not b.events, "Unexpected color record access")
    return pair.results()


def report_widths(data):
    """Count the payload bits that a HID host allocates to each report."""
    widths = {}
    report = size = count = 0
    offset = 0
    while offset < len(data):
        item = data[offset]
        offset += 1
        length = (0, 1, 2, 4)[item & 3]
        value = int.from_bytes(data[offset:offset+length], "little")
        offset += length
        if item == 0x85:
            report = value
        elif item == 0x75:
            size = value
        elif item in (0x95, 0x96):
            count = value
        elif item in (0x81, 0x91):
            key = ("in" if item == 0x81 else "out", report)
            widths[key] = widths.get(key, 0) + size * count
    require(offset == len(data), "Truncated HID item")
    return widths


def compare_reports(elf, app):
    pair = UsbPair(elf, app)
    for mode in (0, 10, 11, 12, 18):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
        for interface in (*range(6), 0x100, 0xffff):
            length = pair.call("hid_descriptor_length", 0x1E00492, interface, result=True)
            address = pair.call("hid_descriptor", 0x1E004B0, interface, result=True)
            if not length:
                require(not address and interface not in (0, 3), "Unsupported HID index")
                continue
            data = pair.rebuilt.load(address, length)
            require(data == pair.factory.load(address, length), "USB report descriptor")
            expected = {("in", 0): 112} if mode == 10 else {
                **{("in", n): 504 for n in (0x30, 0x21, 0x81)},
                **{("out", n): 504 for n in (1, 0x10, 0x80, 0x82)},
            }
            require(report_widths(data) == expected, "HID report sizes")
    return pair.results()


def compare_features(elf, app):
    from usb import DEVICE, WORK

    request = WORK + 536
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STATE, 1024)), Endpoint)
    for cpu in pair.both:
        cpu.write(STATE, "I", BUFFER)
        cpu.write(DEVICE+4, "I", WORK)
    for workspace in (0, WORK):
        for cpu in pair.both:
            cpu.write(CONTROLLER+412, "I", workspace)
        pair.call("hid_expect_report", 0x1E004D8, DEVICE)
    rng = Random(0x1E00A12)
    for present, count in product((0, STATE), (0, 1, 23, 63, 64)):
        data = rng.randbytes(64)
        for cpu in pair.both:
            cpu.write(CONTROLLER+384, "I", present)
            cpu.store(BUFFER, data)
        pair.call("usb_control_read", 0x1E009FA, WORK, count)

    # The SETUP words are also readable in a byte-aligned control buffer.
    for setup, value, length, first, mode, level in product(
            (request, WORK + 1), (0, 0x201, 0x313, 0x3f4, 0x3f5), (23, 64),
            (0, 1), (1, 11), (0, 63, 64, 255)):
        packet = bytes([first, mode, 0x55 if first else 0, 0xaa, level]) + rng.randbytes(59)
        for cpu in pair.both:
            cpu.store(BUFFER, packet)
            cpu.write(CONTROLLER+324, "B", 1)
            cpu.write(CONTROLLER+328, "I", first * 0xffffffff)
            cpu.write(setup, "BBHHH", 0x21, 9, value, 0, length)
        pair.call("hid_set_report", 0x1E00A12, DEVICE, setup, result=True)
        if value == 0x3f4:
            flags = first * 0xffffffff
            expected = flags & ~(1 << 11) if mode == 11 else flags | (1 << 11)
            require(pair.factory.read(CONTROLLER + 328, "I") == (expected,), "USB feature mode")
        if value == 0x313:
            require(pair.factory.load(CONTROLLER+626, 6) == packet[1:7][::-1], "USB peer address")
            require(pair.factory.load(CONTROLLER+772, 16) == packet[7:23], "USB pairing record")
    return pair.results()
