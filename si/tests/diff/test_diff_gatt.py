"""Query the factory and reconstructed GATT profiles over identical ACL frames."""

from itertools import product
from struct import pack, unpack_from

from addresses import at, field, size
from board import CONTROLLER, HCI_SEND, controller
from machine import require
from test_diff_hid import report_widths
from test_diff_le_acl import ACL_FRAME, LeHost, LePair, PACKET

REQUEST = field("Controller.le_request")
END_HIGH = field("Controller.le_request.end") + 1
REPLY_LENGTHS = at("firmware_revision", "header[3]")


class Server(LeHost):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.write(at("send_packet"), "I", HCI_SEND)
        self.hook(HCI_SEND, self.transmit)
        self.hook("task_delay",
                  lambda ticks, *_: self.events.append(("delay", ticks)))

    def transmit(self, kind, address, size, _):
        require(kind == 2 and size <= 256, "GATT HCI ACL")
        frame = self.load(address, size)
        if len(frame) >= 9 and frame[8] == 13:
            self.spare, = self.read(address+size, "B")
        self.events.append(("hci", frame))


class DiscoveryServer(Server):
    ordered_windows = ((CONTROLLER, 6712), (PACKET, 512))

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.reply_bases = {}
        self.expected_buffer = None

    def transmit(self, kind, address, size, unused):
        if self.expected_buffer is not None:
            # The callback receives the ACL header. Templates retain their
            # leading H4 byte, while variable-value reads skip that byte.
            capacity = {"standard": 53, "secondary": 32, "value": 255}[self.expected_buffer]
            base = address - 1
            if self.expected_buffer != "value":
                require(self.read(base, "B") == (2,), "H4 ATT template")
            require(size+1 <= capacity, "ATT response capacity")
            require(self.cpu.get_reg("sp") <= base <= self.call_stack-capacity,
                    "Stack ATT reply")
            previous = self.reply_bases.setdefault(self.expected_buffer, base)
            require(base == previous, "Shared ATT workspace")
        super().transmit(kind, address, size, unused)


def test_gatt(elf, app):
    pair = LePair(elf, app, DiscoveryServer)
    pair.prepare()

    def query(opcode, start, end, *words, workspace=None):
        for cpu in pair.both:
            cpu.expected_buffer = workspace
        request = pack("<B" + "H"*(2+len(words)), opcode, start, end, *words)
        try:
            effects = pair.receive(4, request, 0x2350)
        except AssertionError as error:
            raise AssertionError(f"Profile {profile} request {request.hex()} {error}") from error
        if not effects:
            return None
        kind, frame = effects[0]
        require(kind == "hci" and unpack_from("<4H", frame) ==
                (0x350, len(frame)-4, len(frame)-8, 4),
                "Attribute response transport")
        return frame[8:]

    for profile in (0, 1, 4):
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", profile)
            cpu.write(controller("host_pending"), "B", 0)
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
        require(query(4, 11, 11) == pack("<BBHH", 5, 1, 11, 0x2902), "Service Changed CCCD")
        require(query(4, 15, 15) == pack("<BB4H", 5, 1, 15, 0x2902, 16, 0x2803),
                "Serial TX CCCD and next declaration")
    # On SI the three largest replies reuse the short-packet base. The
    # last three bytes occupy part of an inactive 16-byte scratch field.
    for cpu in pair.both:
        cpu.write(controller("flashplay.pair"), "B", 1)
    profile = 1
    # The HID service table accepts only the open-ended discovery range.
    # A finite end still fails when it covers all published handles.
    for start in (1, 17, 22, 34, 41, 42, 47):
        require(query(16, start, 65534, 0x2800) == pack("<BBHB", 1, 16, start, 10),
                "Primary service discovery requires the last ATT handle")
    require(query(16, 1, 65534, 0x2801) == pack("<BBHB", 1, 16, 1, 10),
            "Secondary service discovery requires the last ATT handle")
    for first, last, width, count, workspace in (
            (22, 40, 7, 6, "standard"), (41, 49, 21, 2, "standard"),
            (16, 21, 21, 2, "standard"), (12, 16, 7, 2, "secondary"),
            (17, 33, 7, 3, "secondary"), (23, 33, 7, 3, "secondary"),
            (1, 11, 7, 3, "standard")):
        for cpu in pair.both:
            cpu.store(cpu.call_stack-ACL_FRAME+60, b"\xa5"*16)
        response = query(8, first, last, 0x2803, workspace=workspace)
        require(response[:2] == bytes([9, width]) and len(response) == 2+width*count,
                "Characteristic list in selected workspace")
        tail = response[-3:] if width*count == 42 else b""
        for cpu in pair.both:
            require(cpu.load(cpu.call_stack-ACL_FRAME+60, 16) == tail.ljust(16, b"\xa5"),
                    "Only a full declaration list borrows the start of the transfer slot")
    # Check both HID write handles against the actual discovery replies.
    require(query(8, 36, 41, 0x2803)[:7] == pack("<BBHBH", 9, 21, 38, 16, 39),
            "UART TX notification characteristic")
    require(query(4, 40, 41) == pack("<BB4H", 5, 1, 40, 0x2901, 41, 0x2902),
            "UART description and client configuration")
    require(query(8, 47, 50, 0x2803) == pack("<BBHBHH", 9, 7, 48, 0x12, 49, 0x2a19),
            "Battery Level notification characteristic")
    require(query(4, 50, 50) == pack("<BBHH", 5, 1, 50, 0x2902), "Battery Level CCCD")
    for first, last in ((10, 11), (21, 21), (48, 49)):
        require(query(4, first, last, workspace="standard")[0] == 5, "Discovery descriptor list")
    for request in ((6, 1, 65535, 0x2800, 0x1800), (6, 1, 65535, 0x2800, 0x1801),
                    (6, 1, 65535, 0x2800, 0x180a), (6, 8, 65535, 0x2800, 0x1800),
                    (8, 15, 40, 0x2802), (8, 1, 65535, 0x2a00), (8, 1, 65535, 0x2a50)):
        require(query(*request, workspace="standard"), "Service and attribute list")
    for start in (17, 22, 34, 41, 42, 47):
        require(query(16, start, 65535, 0x2800, workspace="standard"), "HID service group")
    profile = 4
    for cpu in pair.both:
        cpu.write(controller("flashplay.pair"), "B", profile)
    for request in ((8, 8, 11, 0x2803), (16, 1, 65535, 0x2800), (16, 12, 65535, 0x2800)):
        require(query(*request, workspace="standard"), "Serial profile list")
    for cpu in pair.both:
        first, second = cpu.reply_bases["standard"], cpu.reply_bases["secondary"]
        require(first+53 <= second or second+32 <= first, "Disjoint H4 discovery buffers")
        require(second == cpu.call_stack-ACL_FRAME+460, "Classic slot for ATT declarations")
        require(first == cpu.call_stack-ACL_FRAME+10, "H4 discovery buffer")
    # Replace the wire type just as the host publishes the CID. A
    # Find By Type Value request reads its trailing value separately.
    for profile in (1, 4):
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", profile)
        for opcode, type_id, words in ((6, 0x2800, (0x1800,)), (8, 0x2a00, ()), (16, 0x2800, ())):
            reference = query(opcode, 1, 65535, type_id, *words)
            for cpu in pair.both:
                cpu.write(controller("le_request"), "H", 0)
                cpu.change = (REQUEST, 4, PACKET+13, pack("<H", 0x2802))
            reply = query(opcode, 1, 65535, type_id, *words)
            require(all(cpu.change is None for cpu in pair.both) and reply == reference,
                    "Attribute type captured before the CID store")
        if profile == 1:
            for cpu in pair.both:
                cpu.write(controller("le_request"), "H", 0)
                cpu.change = (REQUEST, 4, PACKET+15, pack("<H", 0x1801))
            require(query(6, 1, 65535, 0x2800, 0x1800) == pack("<BHH", 7, 8, 11),
                    "Find By Type Value reads the service after storing the CID")

    # Replace the first handle just as the range is published. Discovery
    # can match the new range and still use the original handle on error.
    # The characteristic search reports the live first handle instead.
    for profile, request, replacement, reply, handle in (
            (1, (4, 1, 11), 10, 5, 10),
            (1, (4, 10, 11), 1, 1, 10),
            (1, (6, 1, 65535, 0x2800, 0x1800), 8, 1, 12),
            (1, (8, 1, 7, 0x2803), 2, 1, 2),
            (1, (8, 15, 40, 0x2802), 1, 1, 15),
            (1, (8, 1, 40, 0x2802), 15, 9, 16),
            (1, (8, 1, 65535, 0x2a00), 8, 9, 3),
            (1, (8, 8, 65535, 0x2a50), 1, 9, 16),
            (1, (16, 1, 65535, 0x2800), 17, 17, 17),
            (1, (16, 1, 65535, 0x2801), 2, 1, 1),
            (4, (4, 11, 11), 20, 5, 11),
            (4, (8, 8, 11, 0x2803), 12, 9, 9),
            (4, (16, 12, 65535, 0x2800), 1, 17, 12)):
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", profile)
            cpu.write(CONTROLLER+END_HIGH, "B", 0x80)
            cpu.change = (END_HIGH, request[2] >> 8, controller("le_request.start"),
                          pack("<H", replacement))
        frame = query(*request)
        require(all(cpu.change is None for cpu in pair.both) and frame and
                frame[0] == reply and unpack_from("<H", frame, 2) == (handle,),
                f"Discovery handle after replacing {request}")

    # Inline templates keep the incoming channel, including the special
    # Find By Type Value error. Common ATT helpers resample the bearer.
    for request, channel in (((4, 10, 11), 4), ((4, 11, 11), 0x2345),
                             ((6, 8, 65535, 0x2800, 0x1800), 4),
                             ((8, 7, 11, 0x2803), 4), ((16, 1, 65535, 0x2801), 0x2345)):
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", 1)
            cpu.write(controller("le_request"), "H", 0)
            cpu.change = (REQUEST, 4, controller("att_channel"), pack("<H", 0x2345))
        payload = pack("<B" + "H"*(len(request)-1), *request)
        effects = pair.receive(4, payload, 0x2350)
        require(all(cpu.change is None for cpu in pair.both) and effects and
                unpack_from("<H", effects[0][1], 6) == (channel,), f"Discovery CID for {request}")
    return pair.results()


class ReadServer(DiscoveryServer):
    ordered_windows = DiscoveryServer.ordered_windows + (
        (at("runtime", "main_version"), 4),
        # Ordered memory holds whole words; the record ends in the middle of one.
        (at("firmware_revision"), size("firmware_revision") + 3 & ~3))
    observe_spare = False
    inspect_version = False

    def transmit(self, kind, address, size, unused):
        if self.inspect_version:
            self.version_copy = self.load(address-1, 17)
        if self.observe_spare:
            self.spare, = self.read(address+size, "B")
        super().transmit(kind, address, size, unused)


def test_reads(elf, app):
    pair = LePair(elf, app, ReadServer)
    pair.windows += ((at("firmware_revision"), size("firmware_revision")),)

    replacement = None

    def post(cpu, task, code, count, pointer):
        if replacement is not None:
            cpu.write(controller("att_channel"), "H", 0x2345)
            cpu.write(controller("advertisement"), "BB20s", len(replacement), 9, replacement)
        cpu.events.append(("post", cpu.load(task, cpu.strlen(task)), code, count, pointer))

    for cpu in pair.both:
        cpu.hook("task_post", lambda *args, c=cpu: post(c, *args))

    def read(handle, workspace=None):
        for cpu in pair.both:
            cpu.expected_buffer = workspace
        events = pair.receive(4, pack("<BH", 10, handle))
        if workspace is not None:
            require(events and events[-1][0] == "hci", f"ATT read response for {handle}")
            for cpu in pair.both:
                cpu.expected_buffer = None
        return events

    for profile, enabled in product((0, 1, 4), (0, 1)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", profile)
            cpu.write(controller("host_enabled"), "B", enabled)
            cpu.write(controller("advertisement"), "BB19s", 20, 9, b"Flydigi Vader 5 Pro")
        for handle in range(1, 54):
            effects = read(handle)
            if profile == 1 and handle == 3:
                require(effects[0] == ("post", b"btmainstack", 0x40000f, 0, 0),
                        "Notify LE connection")
                require(effects[1][1][8:] == b"\x0bFlydigi Vader 5 Pro", "Advertised name")
            if profile == 1 and handle == 49:
                require(effects[0][1][9:] == bytes([100*enabled])+b"mg Block\0", "Battery read")
            if profile == 0:
                require(not effects, "Inactive HID attributes")

    # A Read Response for a fixed attribute reuses the discovery buffer.
    # Variable-length name and report-map replies share a separate tail
    # of the ACL frame. Exercise both with the same live transport.
    for cpu in pair.both:
        cpu.write(controller("flashplay.pair"), "B", 1)
        cpu.expected_buffer = "standard"
    pair.receive(4, pack("<BHH", 4, 10, 11))
    for handle in (5, 7, 11, 14, 15, 19, 20, 25, 29, 30, 31, 34, 35, 38, 40, 45, 49):
        read(handle, "standard")
    for handle in (3, 21, 28):
        read(handle, "value")
    for cpu in pair.both:
        standard, value = cpu.reply_bases["standard"], cpu.reply_bases["value"]
        require(standard+53 <= value or value+255 <= standard, "Disjoint ATT reply buffers")
        require(value == cpu.call_stack-ACL_FRAME+617, "ATT value ends at the saved registers")
        require(standard == cpu.call_stack-ACL_FRAME+10, "H4 read buffer")

    for cpu in pair.both:
        cpu.write(controller("flashplay.pair"), "B", 1)
        # A refresh rewrites the separators as well as the four digits.
        cpu.store(at("firmware_revision", "text"), b"-------")
    for version in (0, 0x7121, 0x7228, 0x1234, 0x9999, 0xabcd):
        for cpu in pair.both:
            cpu.write(at("runtime", "main_version"), "H", version)
        digits = b".".join(bytes([0x30 | (version >> shift & 15)]) for shift in (12, 8, 4, 0))
        require(read(14)[0][1][9:] == digits, "Main version formatting")

    # The writable reply length governs the transfer, but the host copies
    # the entire version template into the shared buffer before it sends.
    for cpu in pair.both:
        cpu.write(at("runtime", "main_version"), "H", 0x1234)
        cpu.write(REPLY_LENGTHS, "HH", 10, 6)
        cpu.inspect_version = True
    require(read(14, "standard")[0][1][9:] == b"1.2.3", "Short firmware revision")
    for cpu in pair.both:
        require(cpu.version_copy[10:] == b"1.2.3.4", "Complete firmware revision template")
        cpu.inspect_version = False
        cpu.write(REPLY_LENGTHS, "HH", 12, 8)

    # Change the live CID immediately after the request snapshot. Short
    # templates retain the original channel. The firmware revision uses
    # the current channel after formatting its seven bytes.
    for handle in (5, 14, 20, 21, 25, 31, 40, 49):
        for cpu in pair.both:
            cpu.write(CONTROLLER+END_HIGH, "B", 255)
            cpu.change = (END_HIGH, 0, controller("att_channel"), pack("<H", 0x1234))
        frame = pair.receive(4, pack("<BHH", 10, handle, 0), 0x2350)[0][1]
        require(all(cpu.change is None for cpu in pair.both), "ATT request published")
        require(unpack_from("<H", frame)[0] == 0x350, "Strip packet boundary bits")
        expected = 0x1234 if handle == 14 else 4
        require(unpack_from("<H", frame, 6)[0] == expected, "ATT read channel snapshot")

    for cpu in pair.both:
        cpu.observe_spare = True
    # The final octet is copied to the value buffer but excluded from HCI.
    for replacement in (b"Q!", b"Vader?", b"Flydigi Vader 5 Pro!"):
        frame = read(3)[1][1]
        require(unpack_from("<H", frame, 6)[0] == 0x2345 and frame[9:] == replacement[:-1],
                "Sample channel and name after the connection notification")
        require(pair.factory.spare == pair.rebuilt.spare == replacement[-1], "Unsent name octet")
    replacement = None

    first = read(21)[0][1][9:]
    require(first == read(28)[0][1][9:] and len(first) == 22, "Report map prefix")
    map_spare = pair.factory.spare
    require(pair.rebuilt.spare == map_spare, "Initial report map spare octet")
    for cpu in pair.both:
        cpu.observe_spare = False
    report = bytearray(first)
    while len(report) < 196:
        fragment = pair.receive(4, pack("<BHH", 12, 21, len(report)))[0][1]
        require(fragment[8] == 13 and 9 < len(fragment) <= 31, "Read Blob response")
        report.extend(fragment[9:])
    require(map_spare == report[len(first)], "Next report map octet")
    require(len(report) == 196 and report_widths(report) == {("in", 0): 128},
            "Three touch contacts")
    for offset in range(197):
        for cpu in pair.both:
            cpu.write(controller("control_state"), "B", 0)
        fragment = pair.receive(4, pack("<BHH", 12, 21, offset))[0][1]
        require(fragment[9:] == report[offset:offset+22], "Read Blob offset")
        # The first byte of the following Switch descriptor is Usage Page.
        end = offset + len(fragment) - 9
        expected = report[end] if end < len(report) else 0x05
        require(pair.factory.spare == pair.rebuilt.spare == expected, "Unsent report map octet")
        require(pair.factory.read(controller("control_state"), "B") == (int(offset >= 174),),
                "Control state after final read")
    # The handle is taken from the incoming request. The offset comes
    # from the live range record after the report-read flag is set.
    for offset in (1, 22, 173, 174, 195, 196):
        for start_sampled in (True, False):
            for cpu in pair.both:
                cpu.write(CONTROLLER+END_HIGH, "B", 255)
                cpu.write(controller("touch_report_read"), "B", 0)
                if start_sampled:
                    cpu.change = (END_HIGH, 0, controller("le_request.start"), pack("<H", 28))
                else:
                    cpu.change = (field("Controller.touch_report_read"), 1,
                                  controller("le_request.end"), pack("<H", offset))
            initial = offset if start_sampled else 0
            events = pair.receive(4, pack("<BHH", 12, 21, initial))
            require(all(cpu.change is None for cpu in pair.both), "Read Blob store observed")
            require(events[0][1][9:] == report[offset:offset+22], "Read Blob field sampling")
    require(not pair.receive(4, pack("<BHH", 12, 28, 0)), "No second blob path")
    return pair.results()


class WriteServer(DiscoveryServer):
    replace_block = None
    serial_query = None
    local_block = None
    copies = None
    status_slot = None
    next_handle = None

    def transmit(self, kind, address, size, unused):
        super().transmit(kind, address, size, unused)
        if self.next_handle is not None:
            require(self.load(address+8, 1) == b"\x13", "ATT write response")
            require(self.load(controller("control_state"), 2) == b"\0\0" and
                    self.load(controller("peer_state"), 1) == b"\0", "Response before HID state")
            # A new mailbox record can become visible during delivery.
            self.write(PACKET+9, "H", self.next_handle)
            self.write(controller("le_request.start"), "H", self.next_handle)
            self.write(controller("flashplay.pair"), "B", 4)
            self.next_handle = None

    def run(self, count):
        if self.status_slot is None:
            return super().run(count)
        if self.cpu.pc == self.symbols["flashplay_status"]:
            address, level, major, minor = self.cpu.r[:4]
            require(address == self.call_stack-ACL_FRAME+self.status_slot, "Local status ID")
            require(self.load(address, 4) == b"\x11\x22\x33\x44", "Flashplay status ID")
            require((level, major, minor) == (9, 54, 5), "Flashplay status arguments")
            self.status_slot = None
        return super().run(1)

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if src != self.at(controller("le_write")):
            return result
        mailbox = dst == self.at(controller("flashplay_mailbox"))
        if self.copies is not None:
            self.copies.append(("mailbox" if mailbox else "command", size))
        if not mailbox:
            require(dst == self.call_stack-ACL_FRAME+560, "Local Flashplay block after Classic H4")
            self.local_block = dst
            if self.replace_block is not None:
                require(size == len(self.replace_block), "Flashplay handoff width")
                self.store(src, self.replace_block)
                self.replace_block = None
        return result

    def compare(self, left, right, size, unused):
        if self.serial_query is not None:
            require(size == 4 and left == self.local_block, "Compare local Flashplay command")
            require(right == self.call_stack-ACL_FRAME+580, "Selector follows Flashplay command")
            require(self.load(left, size) == self.serial_query and
                    self.load(right, size) == b"\xa5\xa0\0\0",
                    "Four-octet serial selector")
            self.serial_query = None
        return super().compare(left, right, size, unused)


def test_writes(elf, app):
    pair = LePair(elf, app, WriteServer)
    mapping, slots = at("mapping"), size("mapping")
    motors = at("board", "left")
    pair.windows += ((mapping, slots), (at("patterns"), 1024-slots), (motors, 2))

    def notify(cpu, address, size, *_):
        payload = cpu.load(address, size)
        if size == 16 and payload[:2] == b"\xa5\xa0":
            require(address == cpu.call_stack-ACL_FRAME+60, "Main serial response slot")
        if size == 20 and payload[0] in (0xa5, 0xbb):
            require(address == cpu.call_stack-ACL_FRAME+593, "Shared version and profile reply")
        if size == 4 and payload[:2] == b"\xaa\xcc":
            require(address == cpu.call_stack-ACL_FRAME+613, "Flashplay acknowledgement slot")
        cpu.events.append(("input", payload))

    for cpu in pair.both:
        cpu.hook("att_notify_input", lambda *a, c=cpu: notify(c, *a))

    for profile, handle, pending in product((0, 1), range(1, 54), (0, 1)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", profile)
            cpu.write(controller("host_pending"), "B", pending)
        events = pair.receive(4, pack("<BHH", 18, handle, 1))
        if profile:
            require(events[0][1][8:] == b"\x13", "Write Response")
            flag = {41: "interrupt_state", 50: "control_state"}.get(handle, "peer_state")
            require(pair.factory.read(controller(flag), "B") == (1,), "HID state")
        require(events[profile] == ("delay", 1), "Delay before updating LE parameters")
        require(len(events) == 2+profile-pending, "Only one pending parameter update")

    # The previous request still owns the state transition after the
    # callback. A zero configuration value follows the same write path.
    for handle, replacement, expected in ((41, 50, (0, 1, 1)), (50, 41, (1, 0, 0)),
                                          (42, 41, (0, 0, 1))):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", 1)
            cpu.write(controller("host_pending"), "B", 1)
            cpu.write(controller("control_state"), "BB", 0, 0)
            cpu.write(controller("peer_state"), "B", 0)
            cpu.next_handle = replacement
        pair.receive(4, pack("<BHH", 18, handle, 0))
        for cpu in pair.both:
            state = (*cpu.read(controller("control_state"), "BB"),
                     *cpu.read(controller("peer_state"), "B"))
            require(cpu.next_handle is None and state == expected, "HID state from original write")

    def send(value, *, check_tail=False):
        for cpu in pair.both:
            cpu.write(controller("le_outstanding"), "B", 0)
            if check_tail:
                # A short command leaves the rest of the local block alone.
                # The selector is only staged for four-byte requests.
                cpu.store(cpu.call_stack-ACL_FRAME+560, b"\x6d"*24)
            # Seed the two status IDs, version/profile response and ack.
            cpu.store(cpu.call_stack-ACL_FRAME+584, b"\x6d"*33)
            cpu.local_block = None
            cpu.copies = []
            if value.startswith(b"\xac"):
                cpu.status_slot = 584
            elif value.startswith(b"\xba\xc0"):
                cpu.status_slot = 588
            cpu.serial_query = value if len(value) == 4 else None
        try:
            events = pair.receive(4, b"\x52\x27\x00"+value)
        except AssertionError as error:
            raise AssertionError(f"Flashplay {value.hex()} {error}") from error
        copies = [("mailbox", len(value))]
        if len(value) <= 20:
            copies.append(("command", len(value)))
        for cpu in pair.both:
            require(cpu.copies == copies, f"Flashplay copies for {len(value)} bytes")
            cpu.copies = None
            if check_tail:
                require(cpu.load(cpu.local_block, 24) == value.ljust(24, b"\x6d"),
                        "Unfilled command and selector bytes survive the local copy")
        require(pair.factory.load(pair.factory.call_stack-ACL_FRAME+584, 33) ==
                pair.rebuilt.load(pair.rebuilt.call_stack-ACL_FRAME+584, 33),
                "Flashplay response and untouched tail")
        require(all(cpu.status_slot is None for cpu in pair.both), "Flashplay status sent")
        require(all(cpu.serial_query is None for cpu in pair.both), "Four-byte command compared")
        require(pair.factory.load(controller("flashplay_mailbox"), len(value)) == value,
                "Flashplay mailbox")
        return events[0][1] if events else None

    def checked(data):
        return data + bytes([sum(data) & 255])

    def block(opcode, page=0, part=0, data=bytes(16)):
        request = checked(bytes([opcode, page, part])+data)
        reply = send(request)
        if opcode != 0x5f:
            require(reply == b"\xaa\xcc"+request[-2:], "Block acknowledgement")
        return reply

    pair.prepare()
    for cpu in pair.both:
        cpu.write(controller("flashplay.pair"), "B", 1)
        cpu.write(controller("interrupt_state"), "B", 1)
        cpu.write(controller("sample"), "B", 0x59)
        cpu.write(controller("mapping.output"), "B", 2)
    serial = pair.factory.load(controller("serial"), 13)
    # All four-byte commands reach the ROM comparison, even when the
    # serial selector does not match. A new write cannot change its input.
    for cpu in pair.both:
        cpu.replace_block = b"\x77"*4
    require(send(b"\xa5\xa0\0\0") == checked(b"\xa5\xa0"+serial), "Main serial number")
    require(all(cpu.replace_block is None for cpu in pair.both), "Short command staged")
    for index in range(4):
        request = bytearray(b"\xa5\xa0\0\0")
        request[index] ^= 1
        require(not send(bytes(request)), "All serial selector bytes participate")
    version = checked(b"\xa5\x01"+bytes(4)+b"\x36\x05"+bytes(11))
    require(send(b"\xa5\x01", check_tail=True) == version, "SI version")
    for mode in range(4):
        response = (b"\xac\xc0\x11\x22\x33\x44\xff\xff\x09\0" +
                    bytes([mode & 1, 1, 2, 130, 105, 0, 54, 5, 253, 16]))
        require(send(bytes([0xac, mode])) == send(b"\xba\xc0") == response, "Profile status")
    require(not send(b"\x11\x29\x8a") and pair.factory.load(motors, 2) == b"\x29\x8a",
            "Motor command")
    for length in range(24):
        require(not send(bytes([0x77])*length, check_tail=length == 0),
                "Unrecognized or incomplete data")
    for mode in (0, 1, 2, 3, 4, 255):
        block(0x40, mode)
        block(0x41, mode)
    block(0x55, data=pair.rng.randbytes(16))
    block(0x52)
    require(pair.factory.load(mapping, slots) == bytes([255])*slots, "Clear mapping")
    wire = b"\xfd\xcc"+pair.rng.randbytes(1022)
    for i in range(64):
        block(0x51, i//8, i%8, wire[16*i:16*(i+1)])
    native = (wire[:34]+wire[874:883]+wire[34:114]+wire[754:794]+wire[114:274]+
              wire[794:874]+wire[274:754]+bytes([255])*17)
    require(pair.factory.load(mapping, slots) == native, "Flashplay slot order")
    block(0x53)
    for page, part in product(range(9), repeat=2):
        reply = block(0x5f, page, part)
        if page < 8 and part < 8:
            data = pair.factory.load(mapping+page*128+part*16, 16)
            require(reply == checked(bytes([0xbb, 0x30+page, part])+data), "Native block read")
        else:
            require(reply is None, "Outside profile window")

    # When the final request octet appears, the L2CAP length is still
    # on the wire. Both paths subtract the opcode and two-byte handle.
    value = b"\x77\x42\x81\x01\x42\x04"
    for opcode in (18, 0x52):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", 4)
            cpu.write(CONTROLLER+END_HIGH, "B", 0)
            cpu.store(controller("le_write"), bytes(len(value)))
            cpu.change = (END_HIGH, value[1], PACKET+4, b"\x07")
        pair.receive(4, pack("<BH", opcode, 39) + value)
        for cpu in pair.both:
            require(cpu.change is None and cpu.load(controller("le_write"), len(value)) ==
                    value[:4]+bytes(2),
                    "Write length after request publication")

    # A serial Write Request and a Flashplay Write Command stage the
    # entire payload one octet at a time before selecting an opcode.
    value = bytes(range(20, 0, -1))
    for opcode, index in product((18, 0x52), range(len(value)-1)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(controller("flashplay.pair"), "B", 4)
            cpu.store(controller("le_write"), bytes(len(value)))
            cpu.change = (field("Controller.le_write")+index, value[index], PACKET+11+index+1, b"Z")
        pair.receive(4, pack("<BH", opcode, 39) + value)
        staged = value[:index+1] + b"Z" + value[index+2:]
        for cpu in pair.both:
            require(cpu.change is None, "Write payload sampled")
            require(cpu.load(controller("le_write"), len(value)) == staged, "Live LE write buffer")
            if opcode == 0x52:
                require(cpu.load(controller("flashplay_mailbox"), len(value)) == staged,
                        "Flashplay write handoff")

    # Replace a motor level during the copy and observe the resulting
    # command, including the actual feedback fields shared with Main.
    pair.prepare()
    for cpu in pair.both:
        cpu.store(controller("le_write"), bytes(3))
        cpu.change = (field("Controller.le_write"), 0x11, PACKET+12, b"\x45\x67")
    pair.receive(4, b"\x52\x27\x00\x11\x01\x02")
    require(all(cpu.change is None and cpu.load(motors, 2) == b"\x45\x67" for cpu in pair.both),
            "Motor fields after a live write")

    # Once the profile block has been copied, the checksum and the
    # command use the same snapshot even if the receive buffer changes.
    for cpu in pair.both:
        cpu.write(controller("mapping.output"), "B", 1)
        cpu.replace_block = bytes(20)
    block(0x41, 2)
    for cpu in pair.both:
        require(cpu.replace_block is None and cpu.load(controller("le_write"), 20) == bytes(20),
                "Flashplay receive buffer replaced")
        require(cpu.read(controller("mapping.output"), "B") == (2,),
                "Original output profile selected")

    # Reuse one live ACL frame for writes, reads and full declarations.
    # Keep different markers in the three bytes preceding the feature
    # slot. Neither write form copies the ATT header into this frame.
    pair.prepare()
    for cpu in pair.both:
        cpu.write(controller("flashplay.pair"), "B", 1)
        cpu.write(controller("host_pending"), "B", 1)
        cpu.write(controller("interrupt_state"), "B", 1)
        cpu.write(controller("le_outstanding"), "B", 0)
        cpu.store(cpu.call_stack-ACL_FRAME, b"\x39"*76)
    pair.rebuilt.store(pair.rebuilt.call_stack-ACL_FRAME, b"\xd7"*3)
    serial_request = b"\x52\x27\x00\xa5\xa0\0\0"
    serial_reply = checked(b"\xa5\xa0"+pair.factory.load(controller("serial"), 13))
    for payload, expected in (
            (serial_request, ("input", serial_reply)),
            (pack("<BHH", 18, 41, 1), ("hci", b"\x13")),
            (pack("<BH", 10, 14), ("hci", b"\x0b")),
            (pack("<BHHH", 8, 22, 40, 0x2803), ("hci", b"\x09\x07")),
            (serial_request, ("input", serial_reply)),
            (pack("<BHH", 18, 50, 0), ("hci", b"\x13")),
            (pack("<BHHH", 8, 41, 49, 0x2803), ("hci", b"\x09\x15"))):
        event, data = pair.receive(4, payload)[0]
        require(event == expected[0] and
                (data == expected[1] if event == "input" else data[8:].startswith(expected[1])),
                "ATT reply on repeated write and declaration requests")
        require(pair.factory.load(pair.factory.call_stack-ACL_FRAME, 3) == b"\x39"*3 and
                pair.rebuilt.load(pair.rebuilt.call_stack-ACL_FRAME, 3) == b"\xd7"*3,
                "Reserved bytes before the ACL reply")
        require(pair.factory.load(pair.factory.call_stack-ACL_FRAME+3, 73) ==
                pair.rebuilt.load(pair.rebuilt.call_stack-ACL_FRAME+3, 73),
                "Complete primary reply and transfer workspace after frame reuse")
    return pair.results()
