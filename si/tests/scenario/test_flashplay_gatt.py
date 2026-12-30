"""Ask the SI for its GATT database as a phone does after it connects: the
services, the characteristics, the descriptors and every value."""

from struct import pack, unpack_from

from addresses import field
from arm_link import images
from board import packet
from charge_cycle import wake
from host_radio import ATT, TX
from machine import require
from test_arm_switch import cable_tick
from test_classic_link import GROUP_WIRED, SELECT, SUPPLY_FRAMES, until_end, watch_end
from test_flashplay_profiles import Phone

# Requests of the attribute protocol.
ERROR, MTU, FIND_INFORMATION, FIND_BY_TYPE, READ_BY_TYPE = 0x01, 0x02, 0x04, 0x06, 0x08
READ, READ_BLOB, READ_MULTIPLE, READ_BY_GROUP = 0x0A, 0x0C, 0x0E, 0x10
WRITE, PREPARE, EXECUTE, WRITE_COMMAND, CONFIRMATION = 0x12, 0x16, 0x18, 0x52, 0x1E
NOTIFICATION = 0x1B
# The LLID of the first piece of a message.
START = 2
# Types of attributes.
PRIMARY, SECONDARY, INCLUDE, CHARACTERISTIC, CONFIGURATION = 0x2800, 0x2801, 0x2802, 0x2803, 0x2902
NAME, APPEARANCE, BATTERY_LEVEL, REPORT, REPORT_MAP = 0x2A00, 0x2A01, 0x2A19, 0x2A4D, 0x2A4B
REPORT_REFERENCE = 0x2908
# Services that a host looks for by their value.
SERVICES = (0x1800, 0x1801, 0x180A, 0x180F, 0x1812, 0x1234)
LAST = 0xFFFF
# Frames in which an answer comes, behind the reports that the radio holds.
PATIENCE = 8
# The longest blob that is read on, in pieces of the default MTU.
PIECE, PIECES = 22, 12
# Handles in the longest range that is asked for.
SPAN = 18
# Frames that the pad is given to leave the phone for the cable.
REST = 20
# The handle of the report map of the touch screen, and its length.
MAP_HANDLE, MAP_SIZE = 21, 196


class Host(Phone):
    """The phone, asking for attributes."""

    def __init__(self, main, source):
        super().__init__(main, source)
        self.answers = []

    def outgoing(self):
        """What the radio holds. A long value goes out in pieces: the first
        has the lengths of the whole message, the others follow it."""
        si = self.si
        packets = []
        for packet in si.read(TX, "II"):
            if packet:
                header, size = si.read(packet + field("LePacket.header"), "HB")
                data = si.load(packet + field("LePacket.payload"), size)
                packets.append(data if header >> 4 & 3 == START else bytes((header >> 4 & 3,)) + data)
        return packets

    def ask(self, request):
        """The answer to a request, or nothing when the SI gives none."""
        self.receive(request)
        answer = b""
        for _ in range(PATIENCE):
            for message in self.frame():
                if len(message) < 5:
                    continue
                channel, opcode = unpack_from("<HB", message, 2)
                if channel == ATT and opcode != NOTIFICATION and not answer:
                    answer = message[4:]
            if answer:
                break
        self.answers.append((request, answer))
        return answer

    def walk(self, opcode, tail, step):
        """Repeat a request over a range that starts after the last answer.
        step gives the handle to go on from, out of an answer."""
        start, count = 1, 0
        while start <= LAST and count < 64:
            answer = self.ask(pack("<BHH", opcode, start, LAST) + tail)
            count += 1
            if not answer or answer[0] == ERROR:
                break
            start = step(answer) + 1
        return count


def last_of_list(answer):
    """The handle of the last record of an answer with records of one length."""
    length = answer[1]
    records = (len(answer) - 2) // length
    return unpack_from("<H", answer, 2 + length*(records - 1))[0]


def last_group(answer):
    length = answer[1]
    records = (len(answer) - 2) // length
    return unpack_from("<H", answer, 2 + length*(records - 1) + 2)[0]


def last_information(answer):
    length = 4 if answer[1] == 1 else 18
    records = (len(answer) - 2) // length
    return unpack_from("<H", answer, 2 + length*(records - 1))[0]


def last_found(answer):
    return unpack_from("<H", answer, len(answer) - 2)[0]


def discover(host):
    """What a host asks first: the services, what they include, the
    characteristics and the descriptors."""
    host.ask(pack("<BH", MTU, 185))
    for kind in (PRIMARY, SECONDARY):
        host.walk(READ_BY_GROUP, pack("<H", kind), last_group)
    for service in SERVICES:
        host.walk(FIND_BY_TYPE, pack("<HH", PRIMARY, service), last_found)
    for kind in (INCLUDE, CHARACTERISTIC, NAME, APPEARANCE, BATTERY_LEVEL, REPORT, REPORT_MAP,
                 REPORT_REFERENCE, CONFIGURATION):
        host.walk(READ_BY_TYPE, pack("<H", kind), last_of_list)
    host.walk(FIND_INFORMATION, b"", last_information)


def ranges(host, end):
    """Requests over ranges that begin and end inside the database, and ones
    that no database can answer."""
    # The pad answers a range only when it begins and ends where a host
    # that it knows would begin and end one, so every pair is asked that is
    # no longer than the longest service.
    for start in range(1, end + 2):
        for stop in (*range(start, min(start + SPAN, end + 1) + 1), LAST):
            host.ask(pack("<BHH", FIND_INFORMATION, start, stop))
            host.ask(pack("<BHHH", READ_BY_TYPE, start, stop, CHARACTERISTIC))
            host.ask(pack("<BHHH", READ_BY_GROUP, start, stop, PRIMARY))
    for opcode in (FIND_INFORMATION, READ_BY_TYPE, READ_BY_GROUP, FIND_BY_TYPE):
        tail = pack("<H", PRIMARY) if opcode != FIND_INFORMATION else b""
        host.ask(pack("<BHH", opcode, 0, LAST) + tail)
        host.ask(pack("<BHH", opcode, 9, 3) + tail)
        host.ask(pack("<BHH", opcode, end + 1, LAST) + tail)
    # A type of sixteen bytes, as the vendor's services have.
    host.ask(pack("<BHH", READ_BY_TYPE, 1, LAST) + bytes(range(16)))
    host.ask(pack("<BHH", READ_BY_GROUP, 1, LAST) + bytes(range(16)))
    host.ask(pack("<BHHH", READ_BY_GROUP, 1, LAST, CHARACTERISTIC))


def values(host, end):
    """Every value, whole and in pieces."""
    for handle in range(end + 3):
        answer = host.ask(pack("<BH", READ, handle))
        offset = PIECE
        while answer and answer[0] != ERROR and len(answer) > PIECE and offset <= PIECE*PIECES:
            answer = host.ask(pack("<BHH", READ_BLOB, handle, offset))
            offset += PIECE
        host.ask(pack("<BHH", READ_BLOB, handle, 0))
    # The last pieces of the report map, and the empty one at its end. The
    # images differ past the end on purpose: the rebuilt one answers Invalid
    # Offset there, so nothing is read from there.
    for offset in (MAP_SIZE - PIECE, MAP_SIZE - PIECE + 1, MAP_SIZE - 1, MAP_SIZE):
        host.ask(pack("<BHH", READ_BLOB, MAP_HANDLE, offset))
    host.ask(pack("<B3H", READ_MULTIPLE, 3, 5, 7))


def writes(host, end):
    """Values written to every handle, with an answer and without one."""
    for handle in range(end + 2):
        for value in (b"\0\0", b"\1\0"):
            host.ask(pack("<BH", WRITE, handle) + value)
    for handle in range(end + 2):
        host.receive(pack("<BH", WRITE_COMMAND, handle) + b"\1\0")
        host.frame()
        host.receive(pack("<BH", WRITE_COMMAND, handle) + b"\0\0")
        host.frame()
    host.ask(pack("<BHH", PREPARE, 3, 0) + b"name")
    host.ask(pack("<BB", EXECUTE, 1))
    # Requests that the protocol does not have, a confirmation that nothing
    # asked for, and requests cut short.
    for request in (b"\x7f", bytes((CONFIRMATION,)), bytes((READ,)), bytes((READ_BY_TYPE, 1)),
                    bytes((FIND_INFORMATION, 1, 0)), bytes((WRITE, 3)), bytes((MTU,))):
        host.ask(request)
    # The notifications of the pad and of the serial channel back on.
    for handle in (25, 41):
        host.ask(pack("<BHH", WRITE, handle, 1))


def run(main, source):
    host = Host(main, source)
    host.connect()
    discover(host)
    groups = [answer for request, answer in host.answers
              if request[0] == READ_BY_GROUP and answer[:1] == bytes((READ_BY_GROUP + 1,))]
    require(groups, "Services of the database")
    end = max(last_group(answer) for answer in groups)
    require(end > 41, "The database ends after the serial channel")
    ranges(host, end)
    values(host, end)
    writes(host, end)
    # The pad still reports after all this.
    host.play((1, 1, 0, 0))
    host.complete()
    si = host.si
    require(si.contents() == host.saved, "Reading the database changed NOR")
    # A supply comes, and Main selects the cable: the pad leaves the phone
    # with a reset.
    watch_end(si)
    wake(si, True, True, full=False)
    for _ in range(SUPPLY_FRAMES):
        cable_tick(si)
        host.frame()
    si.transaction(packet(SELECT, bytes((GROUP_WIRED, 0))))
    left = until_end(host.frame, REST)
    require(left is not None and left[0] == "reset", "A reset for the cable")
    return dict(answers=host.answers, requests=si.requests, replies=host.link.bus.replies,
                events=host.events, radio=host.transfers, states=host.states, end=left,
                nor=si.contents())


def test_flashplay_gatt(main, elf, app):
    main = main.read_bytes()
    original, rebuilt = (run(main, source) for source in images(elf, app))
    for kind, expected in original.items():
        require(rebuilt[kind] == expected, f"GATT database {kind}")
