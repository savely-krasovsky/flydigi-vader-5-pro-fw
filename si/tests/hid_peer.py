"""Discover the Flashplay HID services as a Central using the advertised ranges."""

from struct import iter_unpack, pack, unpack_from
from uuid import UUID

from machine import require
from test_diff_hid import report_widths


def discover_hid(request):
    bank = 0

    def query(opcode, *words):
        nonlocal bank
        pdu = pack("<B"+"H"*len(words), opcode, *words)
        reply = request(bank, pdu, wait=opcode == 16 and words[0] == 1)
        bank ^= 1
        return reply

    def records(opcode, start, end, uuid):
        # Read By Group Type continues at the next service. Read By
        # Type continues at the handle following the last declaration.
        group = opcode == 16
        while start < end:
            result = query(opcode, start, end, uuid)
            if result == pack("<BBHB", 1, opcode, start, 10):
                break
            require(result[0] == opcode+1 and result[1] in ((6, 20) if group else (7, 21)),
                    "ATT discovery record format")
            size = result[1]
            require(len(result) > 2 and (len(result)-2) % size == 0, "ATT discovery record count")
            for index in range(2, len(result), size):
                row = result[index:index+size]
                first, = unpack_from("<H", row)
                last, = unpack_from("<H", row, 2 if group else 3)
                require(start <= first < last <= end, "Discovered handle range")
                yield row
                start = (last if group else first)+1

    def type_id(data):
        return int.from_bytes(data, "little") if len(data) == 2 else UUID(bytes=data[::-1])

    require(query(2, 133) == b"\x03\x17\0", "HID ATT MTU")
    services = {unpack_from("<HH", row): type_id(row[4:]) for row in records(16, 1, 65535, 0x2800)}
    require(services == {
        (1, 7): 0x1800, (8, 11): 0x1801, (12, 16): 0x180A, (17, 33): 0x1812,
        (34, 41): UUID("6e400001-b5a3-f393-e0a9-e50e24dcca9e"),
        (42, 46): UUID("00010203-0405-0607-0809-0a0b0c0d1912"),
        (47, 50): 0x180F,
    }, "Flashplay service boundaries and UUIDs")
    values, descriptors = {}, {}
    for first, last in services:
        rows = list(records(8, first, last, 0x2803))
        require(rows, "Service without characteristics")
        for index, row in enumerate(rows):
            _, properties, value = unpack_from("<HBH", row)
            values[value] = type_id(row[5:])
            end = unpack_from("<H", rows[index+1])[0]-1 if index+1 < len(rows) else last
            if value < end:
                reply = query(4, value+1, end)
                require(reply[:2] == b"\x05\x01", "Find Information response")
                items = dict(iter_unpack("<HH", reply[2:]))
                require(list(items) == list(range(value+1, end+1)), "Descriptor handles")
                descriptors[value] = {kind: handle for handle, kind in items.items()}
            if properties & 0x30:
                require(0x2902 in descriptors[value], "Missing client configuration")

    def value_handle(uuid):
        # Input and output share the Report UUID. Each value we read here
        # has a unique UUID in the advertised profile.
        handle, = (handle for handle, kind in values.items() if kind == uuid)
        return handle

    require(len(values) == 16, "Discovered characteristic count")
    require(query(10, value_handle(0x2A01)) == pack("<BH", 11, 0x03C3), "Gamepad appearance")
    require(query(10, value_handle(0x2A04)) == pack("<B4H", 11, 12, 12, 0, 200),
            "Preferred parameters")
    require(query(10, value_handle(0x2A26)) == b"\x0b7.1.2.1", "Main revision")
    require(query(10, value_handle(0x2A4A)) == b"\x0b\x11\x01\0\x02", "HID information")
    # The original Battery Level reply also sends the tail of an image label.
    require(query(10, value_handle(0x2A19)) == b"\x0b\x64mg Block\0",
            "Battery level and label")

    handle = value_handle(0x2A4B)
    fragment = query(10, handle)
    require(fragment[0] == 11, "Read Report Map")
    report = bytearray(fragment[1:])
    while len(fragment) == 23:
        fragment = query(12, handle, len(report))
        require(fragment[0] == 13 and 1 < len(fragment) <= 23, "Read Blob")
        report.extend(fragment[1:])
        require(len(report) <= 196, "HID report map length")
    require(len(report) == 196 and report_widths(report) == {("in", 0): 128}, "Touch report map")
    uart_tx = value_handle(UUID("6e400003-b5a3-f393-e0a9-e50e24dcca9e"))
    return descriptors[uart_tx][0x2902]
