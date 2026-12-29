"""Route host output from the EP1 OUT interrupt to the inbox and EP1 IN."""

from itertools import product
from random import Random

from addresses import at, field
from board import CONTROLLER, HCI_SEND, controller
from machine import require
from test_diff_endpoint import BUFFER, RX, STATE, Endpoint
from test_diff_host_init import put
from test_diff_usb import UsbCallbacks, UsbPair
from usb import DEVICE, WORK

DMA = at("hid_rx")
REPLY = controller("report_work")
PRIOR_REPORT = bytes(range(64))


class Hid(Endpoint):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.auto_ack = True
        self.replace_request = False
        self.first_color_write = None
        self.records = {122: bytes(192), 125: bytes(16)}
        self.hook("records_read", self.read_record)
        self.hook("records_write", self.write_record)
        self.hook("os_time_dly",
                  lambda ticks, *_: self.events.append(("delay", ticks)))
        self.hook(HCI_SEND, self.hci)
        self.write(at("send_packet"), "I", HCI_SEND)

    def hci(self, kind, src, size, _):
        self.events.append(("hci", kind, self.load(src, size)))

    def read_record(self, key, dst, size, _):
        self.events.append(("read", key, size))
        self.store(dst, self.records[key])
        if self.replace_request:
            self.store(controller("hid_output"), b"\x00" * 5)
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
        self.color_source = src
        # The caller leaves the last two bytes of its buffer as they were.
        self.events.append(("write", key, record[:14]))
        self.records[key] = record
        return size


def test_hid(elf, app):
    pair = UsbPair(elf, app, ((CONTROLLER, 6712), (STATE, 512), (DMA, 68),
                              (at("wireless_level"), 1), (at("usb_level"), 1)), Hid)
    for cpu in pair.both:
        cpu.write(controller("endpoints"), "I", STATE)
    pair.call("usb_open_endpoint", 129, 3, 0, BUFFER)
    pair.call("usb_open_endpoint", 1, 3, 1, DMA)
    rng = Random(0x1E06F48)
    a, b = pair.both

    def receive(packet):
        for cpu in pair.both:
            cpu.store(DMA, packet)
            cpu.usb[1, RX] = int(bool(packet))
            cpu.usb[1, RX+1], cpu.usb[1, RX+2], cpu.usb[1, RX+3] = 0, len(packet), 0
        pair.call("hid_receive", 0, 1)

    def process():
        for cpu in pair.both:
            cpu.packets.clear()
        pair.call("hid_process", budget=30000)
        require(a.packets == b.packets, "HID IN packets")
        return a.packets

    for ready, bank, size in product(range(4), (0, 1), (0, 1, 4, 8, 63, 64)):
        for cpu in pair.both:
            cpu.write(controller("hid_ready_mask"), "BB", ready, bank)
        receive(rng.randbytes(size))
        target = bank if ready else 0
        require(a.read(controller("hid_ready_mask"), "BB") == (ready | 1 << target, 1-target),
                "Publish RX bank")
    for mode, ready, paused, link, request in product(
            (10, 11, 18), (0, 1, 2, 3, 4), (0, 1), (0, 1),
            (b"\x00\x08", b"\x01", b"\x02", b"\x10", b"\x80\x01", b"\x80\x02",
             b"\x80\x03", b"\x80\x04", b"\x80\x05", b"\x80\xff")):
        state = bytearray(rng.randbytes(6712))
        put(state, hid_ready_mask=ready, mode=mode, input_paused_for_update=paused,
            link_state=link, disconnect_pending=0, switch_usb=1, suspend_reply=rng.randrange(2),
            endpoints=STATE, **{"rumble_override.active": 0})
        for name in ("hid_output", "hid_mailbox[0]", "hid_mailbox[1]"):
            offset = field(f"Controller.{name}")
            state[offset:offset+len(request)] = request
            state[offset+10] = 0x30
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        process()

    for command in (1, 2, 3, 6, 8, 16, 17, 0x21, 0x22, 0x30, 0x40, 0x43, 0x48, 0xff):
        state = bytearray(6712)
        address = rng.randbytes(6)
        put(state, mode=18, link_state=1, disconnect_pending=1, endpoints=STATE,
            local_address=address)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        receive(b"\x80\x01")
        receive(b"\x80\x02")
        require(process()[0][:10] == b"\x81\x01\x00\x03"+address, "Address response")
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
            cpu.write(controller("flags"), "I", enabled << 15)
        colors = rng.randbytes(13)
        receive(b"\x55\xaa\xa0\x60\x50" + colors)
        # Bytes 14 and 15 of the color record keep their previous stack values.
        stack = rng.randbytes(64)
        for cpu in pair.both:
            cpu.store(cpu.call_stack - len(stack), stack)
        process()
        if enabled:
            for cpu in pair.both:
                tail = cpu.color_source + 14 - (cpu.call_stack - len(stack))
                require(cpu.records[125] == b"\x35" + colors + stack[tail:tail+2],
                        "Color record stack tail")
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


def test_reports(elf, app):
    pair = UsbPair(elf, app)
    for mode in (0, 10, 11, 12, 18):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
        for interface in (*range(6), 0x100, 0xffff):
            length = pair.call("hid_descriptor_length", interface, result=True)
            addresses = [cpu.call("hid_descriptor", interface) for cpu in pair.both]
            pair.check("hid_descriptor")
            if not length:
                require(not any(addresses) and interface not in (0, 3), "Unsupported HID index")
                continue
            original, data = (cpu.load(address, length)
                              for cpu, address in zip(pair.both, addresses, strict=True))
            require(data == original, "USB report descriptor")
            expected = {("in", 0): 112} if mode == 10 else {
                **{("in", n): 504 for n in (0x30, 0x21, 0x81)},
                **{("out", n): 504 for n in (1, 0x10, 0x80, 0x82)},
            }
            require(report_widths(data) == expected, "HID report sizes")
    return pair.results()


def test_features(elf, app):
    request = WORK + field("UsbWorkspace.request")
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STATE, 1024)), Endpoint)
    for cpu in pair.both:
        cpu.write(STATE, "I", BUFFER)
        cpu.write(DEVICE + field("UsbDevice.buffer"), "I", WORK)
    for workspace in (0, WORK):
        for cpu in pair.both:
            cpu.write(controller("usb"), "I", workspace)
        pair.call("hid_expect_report", DEVICE)
    rng = Random(0x1E00A12)
    for present, count in product((0, STATE), (0, 1, 23, 63, 64)):
        data = rng.randbytes(64)
        for cpu in pair.both:
            cpu.write(controller("endpoints"), "I", present)
            cpu.store(BUFFER, data)
        pair.call("usb_control_read", WORK, count)

    # The SETUP words are also readable in a byte-aligned control buffer.
    for setup, value, length, first, mode, level in product(
            (request, WORK + 1), (0, 0x201, 0x313, 0x3f4, 0x3f5), (23, 64),
            (0, 1), (1, 11), (0, 63, 64, 255)):
        packet = bytes([first, mode, 0x55 if first else 0, 0xaa, level]) + rng.randbytes(59)
        for cpu in pair.both:
            cpu.store(BUFFER, packet)
            cpu.write(controller("profile_dirty"), "B", 1)
            cpu.write(controller("flags"), "I", first * 0xffffffff)
            cpu.write(setup, "BBHHH", 0x21, 9, value, 0, length)
        pair.call("hid_set_report", DEVICE, setup, result=True)
        if value == 0x3f4:
            flags = first * 0xffffffff
            expected = flags & ~(1 << 11) if mode == 11 else flags | (1 << 11)
            require(pair.factory.read(controller("flags"), "I") == (expected,), "USB feature mode")
        if value == 0x313:
            require(pair.factory.load(controller("peer_address"), 6) == packet[1:7][::-1],
                    "USB peer address")
            require(pair.factory.load(controller("link_key"), 16) == packet[7:23],
                    "USB pairing record")
    return pair.results()
