"""Compare Switch reports at the HCI callback and USB EP1 DMA register."""

from itertools import product
from random import Random

from board import CONTROLLER, HCI_SEND
from diff_endpoint import BUFFER, STATE, Endpoint
from diff_usb import UsbPair
from machine import Machine, require

REPORT_BUFFER = 0x18000


class Reports(Endpoint):
    toggle_imu = False

    def run(self, count):
        if not self.toggle_imu:
            return super().run(count)
        steps = super().run(1)
        if self.read(REPORT_BUFFER+10, "B") == (0x30,):
            imu, = self.read(CONTROLLER+129, "B")
            self.write(CONTROLLER+129, "B", imu ^ 1)
            self.toggle_imu = False
        return steps

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.auto_ack = True
        self.hook(HCI_SEND, self.transmit)
        self.write(0xE578, "I", HCI_SEND)

    def transmit(self, kind, address, size, _):
        require(kind == 2 and size in (58, 371), "Switch ACL length")
        self.events.append(self.load(address, size))


def checksum(data):
    crc = 0
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = ((crc << 1) ^ (7 if crc & 128 else 0)) & 255
    return crc


def compare(elf, app):
    rng = Random(0x1E0724A)
    pair = UsbPair(elf, app, ((CONTROLLER, 5924), (STATE, 512), (0x28000, 0x3f00)), Reports)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(CONTROLLER+384, "I", STATE)
    pair.call("usb_open_endpoint", 0x1E00C7E, 129, 3, 0, BUFFER)
    for charge, level, imu, wired, link, paused in product(
            (0, 1), (0, 1, 2), (0, 1), (0, 1), (0, 1), (0, 1)):
        data = bytearray(rng.randbytes(5924))
        data[516], data[53], data[129] = charge, level, imu
        data[520], data[224], data[96] = wired, link, paused
        for cpu in pair.both:
            cpu.store(CONTROLLER, data)
            cpu.write(CONTROLLER+384, "I", STATE)
            cpu.packets.clear()
        pair.call("switch_send_standard", 0x1E0724A, budget=50000)
        a, b = pair.both
        require(a.packets == b.packets, "Switch EP1 bytes")
        if wired:
            require(not a.events and len(a.packets) == int(link and not paused), "USB route")
            standard = a.packets[0] if a.packets else None
            if standard:
                require(len(standard) == 64 and standard[49:] == bytes(15), "USB padding")
        else:
            require(not a.packets and len(a.events) == 1, "HCI route")
            standard = a.events[0][9:]
        pair.call("switch_send_extended", 0x1E058A2, budget=50000)
        report = a.events[0][9:]
        require(len(report) == 362 and report[0] == 0x31 and report[49:-1] == data[4364:4676],
                "Extended report body")
        require(report[-1] == checksum(report[49:-1]), "MCU CRC-8")
        if standard:
            require(standard[0] == 0x30 and standard[1:13] == report[1:13], "Shared input")
            require(standard[13:49] == (report[13:49] if imu else bytes(36)), "Motion history")

    # Change the motion setting just as SI starts the report copy. The
    # setting sampled before that copy determines the entire frame.
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("malloc", 0x1E2E53E), lambda *_: REPORT_BUFFER)
        cpu.hook(cpu.symbols.get("free", 0x1E2E340), lambda *_: None)
    for imu in (0, 1):
        for cpu in pair.both:
            cpu.store(REPORT_BUFFER, bytes(100))
            cpu.write(CONTROLLER+520, "B", 0)
            cpu.write(CONTROLLER+129, "B", imu)
            cpu.toggle_imu = True
        pair.call("switch_send_standard", 0x1E0724A, budget=50000)
        for cpu in pair.both:
            require(not cpu.toggle_imu and bool(any(cpu.events[0][22:58])) == bool(imu),
                    "Motion setting is latched before the report copy")
    return pair.results()


class NfcMailbox(Machine):
    completion = None
    status = None

    def run(self, count):
        if self.status is None:
            return super().run(count)
        steps = super().run(1)
        current = self.load(CONTROLLER+4364, 16)
        previous = self.status[-1]
        if current != previous:
            self.status.append(current)
        if self.completion is not None and current[0] == 0x2a:
            self.write(CONTROLLER+332, "I", 0x10 | self.completion)
            self.completion = None
        return steps


def compare_mcu(elf, app):
    from diff_kernel import KernelPair

    rng = Random(0x1E05986)
    pair = KernelPair(elf, app, ((CONTROLLER, 6712),), NfcMailbox)
    buffer = CONTROLLER+4364

    def response():
        pair.call("switch_mcu_response", 0x1E05986, budget=7000)
        return pair.factory.load(buffer, 312)

    for command, phase, flags, block in product(
            (*range(9), 0xff), (0, 1, 2, 3, 4, 5), range(4), (0, 1, 134, 135)):
        data = bytearray(rng.randbytes(6712))
        data[108], data[109], data[113] = command, rng.randrange(9), rng.randrange(8)
        data[114], data[115], data[332] = block, phase, flags << 4
        for cpu in pair.both:
            cpu.store(CONTROLLER, data)
        result = response()
        if command == 6 and phase == 2 and block:
            start = 6172 + (block-1)*4
            require(result[67:71] == data[start:start+4], "One-based page selector")
    data = bytearray(rng.randbytes(6712))
    data[108], data[114], data[115] = 6, 0, 0
    for cpu in pair.both:
        cpu.store(CONTROLLER, data)
    for _ in range(2):
        require(response()[7] == 2, "Polling before tag data")
    first, second = response(), response()
    require(first[67:] + second[7:302] == data[6172:], "Complete synthetic 135-page tag")
    require(response()[7] == 4, "Read complete")

    # The write-completion flag can change while the status response is
    # being written. This frame uses the value sampled at its start.
    for complete in (0, 0x20):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(CONTROLLER+108, "B", 8)
            cpu.write(CONTROLLER+114, "B", 7)
            cpu.write(CONTROLLER+332, "I", 0x10 | complete)
            cpu.completion = complete ^ 0x20
            cpu.status = [bytes(16)]
        result = response()
        require(result[4] == 7 and result[7] == 3, "Write status and block")
        for cpu in pair.both:
            require(cpu.completion is None and cpu.read(CONTROLLER+113, "B") == (5 if complete else 0,),
                    "NFC completion is sampled before publishing status")
            changes = [[i for i, (old, new) in enumerate(zip(a, b)) if old != new]
                       for a, b in zip(cpu.status, cpu.status[1:])]
            require(changes == [[i] for i in (0, 2, 4, 5, 6, 7, 11, 12, 13)],
                    f"NFC status publication order {changes}")
            cpu.status = None
    return pair.results()


def compare_handoff(elf, app):
    class Reply(Reports):
        ordered_windows = ((CONTROLLER, 6712), (REPORT_BUFFER, 384))
        response = None

        def transmit(self, kind, address, size, extra):
            super().transmit(kind, address, size, extra)
            require(size == 371 and self.response is None, "One MCU response")
            self.response = self.read(CONTROLLER+111, "BB2xB"), self.load(address+58, 9)
            self.write(CONTROLLER+111, "BB", 53, 60)
            self.write(CONTROLLER+115, "B", 70)

    pair = UsbPair(elf, app, ((CONTROLLER, 6712), (0x28000, 0x3f00)), Reply)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.regs[0x1E5004] = 1 << 15

    # Replace the request, status counter and read phase during ACL
    # transmission. Check what the callback sees and which changes survive.
    for operation, cmd, mode in ((1, 0, 0), (1, 0, 1), (1, 0, 4),
                                 *((2, cmd, 4) for cmd in (0, 1, 2, 4, 6, 8, 255))):
        packet = bytearray(65)
        packet[19:22] = bytes((operation, cmd, 1))
        packet[24], packet[27] = 32, 1
        packet[46:49] = bytes((3, 10, 12))
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(CONTROLLER+127, "B", mode)
            cpu.write(CONTROLLER+532, "B", int(bool(mode)))
            cpu.store(CONTROLLER+108, bytes((8, 2, 255, 45, 3, 0, 0, 91, 12, 10, 1, 0)))
            cpu.store(CONTROLLER+4364, b"\xa5"*312)
            cpu.response = None
            cpu.write(CONTROLLER+92, "B", 18)
            cpu.write(CONTROLLER+440, "B", 1)
            cpu.write(CONTROLLER+332, "I", 0x90)
            cpu.write(CONTROLLER+60, "B", len(packet))
            cpu.store(CONTROLLER+2632, packet)
        pair.call("gamepad_service", 0x1E084B8, budget=180000)
        for cpu in pair.both:
            final = cpu.read(CONTROLLER+111, "BB2xB")
            if operation == 2 and cmd == 0:
                require(cpu.response is None and final == (45, 3, 91), "Initialize without reply")
                continue
            require(cpu.response is not None, "MCU response reached the ACL callback")
            during, header = cpu.response
            phase = {6: 1, 8: 0}.get(cmd, 91)
            require(during == (45, 3, phase), "Pending request during transmission")
            if operation == 1:
                require(final == (53, 60 + (mode == 1), 70), "Status after transmission")
            else:
                require(final == (0, 60, 70), "Only acknowledge the NFC request")
            if not mode or cmd == 255:
                require(header == b"\xff" + bytes(7) + b"\xa5", "Empty reply preserves payload")
    return pair.results()


def compare_requests(elf, app):
    return requests(elf, app, integrated=False)


def compare_service_requests(elf, app):
    return requests(elf, app, integrated=True)


def requests(elf, app, *, integrated):
    from machine import RETURN
    from memory import BASE, PAGE
    from ram_order import RAM_SIZE

    # The allocator uses the second page from the top of RAM for the
    # first 100-byte request. Its first word is the allocation header.
    request_page = RAM_SIZE - 2 * PAGE

    class Mailbox(Reports):
        ordered_windows = ((CONTROLLER, 6712), (REPORT_BUFFER, 384), (request_page, PAGE))
        observe = None

        def run(self, count):
            if self.observe is None:
                return super().run(count)
            steps = super().run(1)
            if self.observe(self):
                self.observe = None
            return steps

    windows = ((CONTROLLER, 6712), (0x28000, 0x3f00), (request_page, PAGE))
    pair = UsbPair(elf, app, windows, Mailbox)
    for cpu in pair.both:
        cpu.start_stacks()
        if cpu.ram_order is not None:
            cpu.ram_order.watch_pages(BASE, RAM_SIZE, cpu.spans)
        if integrated:
            cpu.regs[0x1E5004] = 1 << 15
    if not integrated:
        pair.factory.hook(0x1E08B0A, lambda *_: pair.factory.cpu.set_reg("rets", RETURN))
    rng = Random(0x1E08A5E)

    def tick(flags, packet):
        for cpu in pair.both:
            cpu.write(CONTROLLER+332, "I", flags)
            cpu.write(CONTROLLER+60, "B", len(packet))
            cpu.store(CONTROLLER+2632, packet)
            if integrated:
                cpu.write(CONTROLLER+92, "B", 18)
                cpu.write(CONTROLLER+440, "B", 1)
        if integrated:
            pair.call("gamepad_service", 0x1E084B8, budget=180000)
        else:
            pair.factory.cpu.set_reg(9, CONTROLLER)
            pair.call("switch_requests", 0x1E08A5E, budget=60000)
        require(not pair.factory.read(CONTROLLER+332, "I")[0] & 0x8B, "Service request consumed")

    for cmd, operation, flags, mode in product((*range(10), 255), (0, 1, 2),
                                               (1, 2, 8, 0x80, 0x90, 0xbf), (0, 1, 4)):
        state = bytearray(rng.randbytes(6712))
        if integrated:
            # Give the rest of the input loop its normal idle state. Keep
            # the randomized MCU response and NFC memory across a request.
            state[:4364] = bytes(4364)
            state[4676:6172] = bytes(6172-4676)
        state[108:120] = bytes((8, 2, 255, 1, 3, 0, 0, 0, 12, 10, 1, 0))
        state[127] = mode
        state[312], state[520], state[532] = 0, 0, int(bool(mode))
        packet = bytearray(rng.randbytes(65))
        packet[19:22] = bytes((operation, cmd, 1))
        packet[24], packet[27] = 32, 1
        packet[46:49] = bytes((3, 10, 12))
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        tick(flags, packet)
        if flags & 128 and operation == 2 and cmd == 8:
            require(pair.factory.load(CONTROLLER+6172+40, 8) == packet[49:57], "First write fragment")
            packet[21], packet[24] = 2, 12
            packet[29:31] = bytes((24, 6))
            tick(0x90, packet)
            require(pair.factory.load(CONTROLLER+6172+48, 4) == packet[25:29], "First section tail")
            require(pair.factory.load(CONTROLLER+6172+96, 6) == packet[31:37], "Next section")
    packet = bytearray(65)
    packet[19:22] = bytes((2, 8, 1))
    packet[24] = 32
    packet[46:57] = bytes((3, 8, 4, 1, 20, 8, 4, 5, 6, 7, 8))
    tick(0x90, packet)
    tag = CONTROLLER + 6172
    require(pair.factory.load(tag+32, 4) == packet[49:53], "First section includes its trailing header")
    require(pair.factory.load(tag+84, 4) == packet[53:57], "Initial fragment retains its offset")

    # A continuation captures its current page and section length once.
    # Changing both fields after the first byte cannot redirect this packet.
    for page, start in ((8, 0), (23, 3), (70, 11)):
        def redirect(cpu):
            if cpu.read(CONTROLLER+119, "B") != (start+1,):
                return False
            require(cpu.load(tag+page*4+start, 1) == b"A", "Data before write offset")
            cpu.write(CONTROLLER+116, "BB", 93, start+2)
            return True

        packet = bytearray(65)
        packet[19:22] = bytes((2, 8, 2))
        packet[24:29] = b"\x04ABCD"
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(CONTROLLER+116, "4B", page, start+8, 1, start)
            cpu.observe = redirect
        tick(0x90, packet)
        for cpu in pair.both:
            require(cpu.observe is None and cpu.load(tag+page*4+start, 4) == b"ABCD",
                    "Retained section through continuation")
            require(cpu.read(CONTROLLER+116, "4B") == (93, start+2, 1, start+4),
                    "Updated page and limit for the next packet")

    # Exercise every continuation length in the 100-byte mailbox. The factory
    # reads both header bytes once the first section ends, even if the declared
    # payload ends in the header. Supply both bytes within the allocation.
    # The longest second section starts at page 117 and ends at the tag limit.
    for length in range(76):
        for first in sorted({1, length-2, length-1, length, length+1}):
            if first < 1 or (first <= length and first+2 > 75):
                continue
            packet = bytearray(100)
            packet[19:22] = bytes((2, 8, 2))
            packet[24] = length
            packet[25:] = bytes(range(1, 76))
            if first <= length:
                packet[25+first:27+first] = bytes((117, 77))
            for cpu in pair.both:
                cpu.store(CONTROLLER, bytes(6712))
                cpu.write(CONTROLLER+116, "4B", 8, first, 1, 0)
            tick(0x90, packet)
            expected = bytearray(540)
            count = min(first, length)
            expected[32:32+count] = packet[25:25+count]
            section = (8, first, 1, length)
            if first <= length:
                tail = max(0, length-first-2)
                expected[468:468+tail] = packet[27+first:25+length]
                section = (117, 77, 2, tail)
            for cpu in pair.both:
                case = f"Continuation length {length}, first section {first}"
                require(cpu.load(tag, 540) == expected, f"{case} tag")
                require(cpu.read(CONTROLLER+116, "4B") == section, f"{case} cursor")

    # Replace the vibration data after the first byte of the report copy.
    # Observe the real request while the worker owns it, before free.
    vibration = bytes(range(1, 11))
    replaced = b"\x5a" + bytes(8) + vibration + bytes(46)

    def refill(cpu):
        core = cpu.cpu
        if core.pc == cpu.symbols.get("malloc", 0x1E2E53E) and core.r[0] == 100:
            cpu.after_malloc = core.get_reg("rets")
        elif core.pc == cpu.after_malloc:
            cpu.request = core.r[0]
            require(cpu.physical(cpu.request) == request_page+4, "MCU request page")
            require(cpu.read(cpu.request, "B") != (0x5a,), "First byte not yet copied")
        elif cpu.request and core.pc == cpu.symbols.get("free", 0x1E2E340):
            require(core.r[0] == cpu.request, "Release the request")
            require(cpu.load(cpu.request, 65) == replaced, "Retain first byte and mailbox length")
            return True
        elif cpu.request and not cpu.replaced and cpu.read(cpu.request, "B") == (0x5a,):
            flags, = cpu.read(CONTROLLER+332, "I")
            require(not flags & 0x80, "Mailbox flag cleared before copy")
            cpu.write(CONTROLLER+60, "B", 1)
            cpu.store(CONTROLLER+2632, bytes(9) + vibration)
            cpu.replaced = True
        return False

    for cpu in pair.both:
        cpu.request = cpu.after_malloc = None
        cpu.replaced = False
        cpu.observe = refill
    tick(0x80, b"\x5a" + bytes(64))
    for cpu in pair.both:
        require(cpu.replaced and cpu.observe is None, "Mailbox replaced during copy")
        require(cpu.load(CONTROLLER+804, 10) == vibration, "Original mailbox length")
    return pair.results()
