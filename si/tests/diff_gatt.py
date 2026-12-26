"""Query the factory and reconstructed GATT profiles over identical ACL frames."""

from itertools import product
from struct import pack, unpack_from

from board import CONTROLLER, HCI_SEND
from diff_le_acl import LeHost, LePair
from machine import require


class Server(LeHost):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.write(0xE578, "I", HCI_SEND)
        self.hook(HCI_SEND, self.transmit)
        self.hook(self.symbols.get("task_delay", 0x1908),
                  lambda ticks, *_: self.events.append(("delay", ticks)))

    def transmit(self, kind, address, size, _):
        require(kind == 2 and size <= 256, "GATT HCI ACL")
        self.events.append(("hci", self.load(address, size)))


def compare(elf, app):
    pair = LePair(elf, app, Server)
    pair.prepare()

    def query(opcode, start, end, *words):
        request = pack("<B" + "H"*(2+len(words)), opcode, start, end, *words)
        try:
            effects = pair.receive(4, request, 0x2350)
        except AssertionError as error:
            raise AssertionError(f"Profile {profile} request {request.hex()} {error}") from error
        if not effects:
            return None
        kind, frame = effects[0]
        require(kind == "hci" and unpack_from("<4H", frame) == (0x350, len(frame)-4, len(frame)-8, 4),
                "Attribute response transport")
        return frame[8:]

    for profile in (0, 1, 4):
        for cpu in pair.both:
            cpu.write(CONTROLLER+1326, "B", profile)
            cpu.write(CONTROLLER+460, "B", 0)
        require(query(2, 127, 0) == bytes([3, 133 if profile == 4 else 23, 0]), "Advertised MTU")
        require(query(8, 1, 65535, 0x2a00) == b"\x09\x15\x03\0Flydigi Vader 5 Pro", "GAP name")
        for start in range(1, 54):
            for end in (*range(start, 54), 65535):
                query(4, start, end)
                query(8, start, end, 0x2803)
            for end, type_id in product((40, 65535), (0x2802, 0x2a00, 0x2a50, 0x2b3a, 0x2a20)):
                query(8, start, end, type_id)
            for type_id in (0x2800, 0x2801, 0x2803):
                query(16, start, 65535, type_id)
        for start, end, uuid in product((1, 8, 12, 50), (10, 65535), (0x1800, 0x1801, 0x180a)):
            query(6, start, end, 0x2800, uuid)
            query(6, start, end, 0x2801, uuid)
        for start, end in ((1, 7), (1, 11), (8, 11), (22, 40), (42, 46)):
            query(16, start, end, 0x2800)
    return pair.results()


def compare_reads(elf, app):
    from diff_hid import report_widths

    pair = LePair(elf, app, Server)
    pair.windows += ((0x29CC, 17),)

    def post(cpu, task, code, count, pointer):
        cpu.events.append(("post", cpu.load(task, cpu.strlen(task)), code, count, pointer))

    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("task_post", 0x259E), lambda *args, c=cpu: post(c, *args))

    def read(handle):
        return pair.receive(4, pack("<BH", 10, handle))

    for profile, enabled in product((0, 1, 4), (0, 1)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(CONTROLLER+1326, "B", profile)
            cpu.write(CONTROLLER+464, "B", enabled)
            cpu.write(CONTROLLER+1376, "BB19s", 20, 9, b"Flydigi Vader 5 Pro")
        for handle in range(1, 54):
            effects = read(handle)
            if profile == 1 and handle == 3:
                require(effects[0] == ("post", b"btmainstack", 0x40000f, 0, 0), "Notify LE connection")
                require(effects[1][1][8:] == b"\x0bFlydigi Vader 5 Pro", "Advertised name")
            if profile == 1 and handle == 49:
                require(effects[0][1][9:] == bytes([100*enabled])+b"mg Block\0", "Battery read")
            if profile == 0:
                require(not effects, "Inactive HID attributes")

    for cpu in pair.both:
        cpu.write(CONTROLLER+1326, "B", 1)
    for version in (0, 0x7121, 0x7228, 0x1234, 0x9999, 0xabcd):
        for cpu in pair.both:
            cpu.write(0x2964, "H", version)
        digits = b".".join(bytes([0x30 | (version >> shift & 15)]) for shift in (12, 8, 4, 0))
        require(read(14)[0][1][9:] == digits, "Main version formatting")

    first = read(21)[0][1][9:]
    require(first == read(28)[0][1][9:] and len(first) == 22, "Report map prefix")
    report = bytearray(first)
    while len(report) < 196:
        fragment = pair.receive(4, pack("<BHH", 12, 21, len(report)))[0][1]
        require(fragment[8] == 13 and 9 < len(fragment) <= 31, "Read Blob response")
        report.extend(fragment[9:])
    require(len(report) == 196 and report_widths(report) == {("in", 0): 128}, "Three touch contacts")
    for offset in range(197):
        for cpu in pair.both:
            cpu.write(CONTROLLER+90, "B", 0)
        fragment = pair.receive(4, pack("<BHH", 12, 21, offset))[0][1]
        require(fragment[9:] == report[offset:offset+22], "Read Blob offset")
        require(pair.factory.read(CONTROLLER+90, "B") == (int(offset >= 174),),
                "Control state after final read")
    require(not pair.receive(4, pack("<BHH", 12, 28, 0)), "No second blob path")
    return pair.results()
