"""Task-level traces for startup, pairing, reconnect and wired transitions."""

from itertools import product
from random import Random
from struct import pack_into

from board import BOARD, CONTROLLER, MODE
from diff_host_init import Host
from diff_kernel import KernelPair
from machine import RETURN, require

START, CABLE, MODE_CHANGE, PAIR, CONNECT, CLASSIC, OFF, LE = (0x400000 + i for i in (1, 2, 3, 4, 7, 8, 10, 14))
STACK = 0x21000
FRAME_SIZE = 80
FRAME = STACK - FRAME_SIZE


class Bluetooth(Host):
    # The mode word is cleared in one access before the selected transport
    # and peer are sampled again. Include the live Controller in this trace.
    # Include both saved pointers, outgoing arguments, the mailbox,
    # page address and wake record in the ordered stack trace.
    ordered_windows = ((CONTROLLER, 5924), (BOARD, 4), (BOARD+92, 4), (MODE, 4),
                       (FRAME, FRAME_SIZE))
    replacement_mode = None
    flag_history = None
    wake_history = None
    watch_report = None
    mode_on_clear = None
    mode_on_copy = None
    mode_on_write = None
    page_change = None

    def run(self, count):
        if self.page_change is not None:
            steps = super().run(1)
            if self.read(FRAME+50+self.page_change, "B")[0]:
                self.store(CONTROLLER+626, b"123456")
                self.page_change = None
            return steps
        if (self.flag_history is None and self.wake_history is None and
                not self.watch_report and self.mode_on_clear is None):
            return super().run(count)
        steps = super().run(1)
        if self.flag_history is not None:
            state = self.read(CONTROLLER+328, "II")
            if not self.flag_history or self.flag_history[-1] != state:
                self.flag_history.append(state)
        if self.wake_history is not None:
            state = self.read(CONTROLLER+500, "I") + self.read(CONTROLLER+152, "H")
            if not self.wake_history or self.wake_history[-1] != state:
                self.wake_history.append(state)
        if self.mode_on_clear is not None and not self.read(CONTROLLER+103, "B")[0]:
            self.write(CONTROLLER+92, "B", self.mode_on_clear)
            self.mode_on_clear = None
        if self.watch_report:
            self.step_report()
        return steps

    def step_report(self):
        source, length, first = self.watch_report
        if self.cpu.pc == self.symbols.get("hid_input_header", 0x1E0518E):
            require(self.cpu.r[0] == length, "HID input report length")
            self.payload = self.cpu.r[1] + 10
            self.store(self.payload, bytes(length))
        if not self.payload:
            return
        # Replace the next source byte only after the preceding byte has
        # reached the packet. The gamepad worker can update the live report.
        value, = self.read(self.payload+self.copied, "B")
        if not value:
            return
        require(value == first+self.copied, "HID input sampled one byte at a time")
        self.copied += 1
        if self.copied == length:
            self.watch_report = None
        else:
            self.write(CONTROLLER+source+self.copied, "B", value+1)

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if dst == CONTROLLER+626 and self.mode_on_copy is not None:
            require(size == 6, "Saved peer address")
            self.write(CONTROLLER+92, "B", self.mode_on_copy)
            self.mode_on_copy = None
        return result

    def detach(self, *_):
        if self.replacement_mode is not None:
            self.write(CONTROLLER+92, "B", self.replacement_mode)
        self.event("detach")

    def launch(self):
        self.start_stacks()
        self.hook(self.symbols.get("p33_reset", 0x198), lambda *_: self.event("reset"))
        self.hook(self.symbols.get("usb_disable", 0x1E01C16), self.detach)
        self.hook(self.symbols.get("usb_send", 0x1E00E6A),
                  lambda ptr, size, *_: self.event("usb", self.load(ptr, size)))
        wait = self.symbols.get("task_wait", 0x2646)
        off = self.symbols.get("shutdown_power_off", 0x272)
        self.stops = (wait, wait+0x2000000, off, off+0x2000000)
        for address in self.stops:
            self.cpu.add_breakpoint(address)
        # The settings writer leaves part of its local record untouched.
        self.store(FRAME, bytes(range(FRAME_SIZE)))
        self.cpu.set_reg("sp", STACK)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.pc = self.symbols.get("bluetooth_task", 0x1E0B4C6)
        self.terminated = False
        self.resume(self.cpu.pc, 2000, self.stops)

    def page(self, address, timeout, *_):
        require(address == FRAME+50, "Reversed page address on Bluetooth stack")
        super().page(address, timeout)

    def p33_access(self, op, address, value):
        self.event("p33", op, address, value)

    def record_read(self, key, dst, size, _):
        require((key, dst, size) == (121, MODE, 4), "Next-mode record")
        self.event("read", key)
        self.store(dst, self.mode_record)
        return size

    def record_write(self, key, src, size, _):
        if key == 121 and self.mode_on_write is not None:
            require((src, size) == (MODE, 4) and self.load(src, size) == bytes(4),
                    "Clear the next-mode word before writing it back")
            require(self.read(CONTROLLER+92, "B") == (self.mode_record[1],) and
                    self.read(CONTROLLER+45, "B") == (self.mode_record[3],),
                    "Publish saved mode and action before the record write")
            mode, action = self.mode_on_write
            self.mode_on_write = None
            self.write(CONTROLLER+92, "B", mode)
            self.write(CONTROLLER+45, "B", action)
        if key == 123:
            require((src, size) == (FRAME+56, 24), "Wake settings on Bluetooth stack")
            require(self.load(src+4, 1) == bytes([60]) and self.load(src+6, 18) == bytes(range(62, 80)),
                    "Reserved bytes in the wake record")
        self.event("write", key, self.load(src, size))
        return size

    def deliver(self, code, result=13):
        self.events.clear()
        cpu = self.cpu
        require(cpu.pc in self.stops[:2], "Bluetooth task waiting")
        require(cpu.get_reg("sp") == FRAME and cpu.r[0] == FRAME+16, "Bluetooth mailbox frame")
        self.write(cpu.r[0], "I", code)
        cpu.set_reg(0, result)
        cpu.pc = cpu.get_reg("rets")
        self.resume(cpu.pc, 50000, self.stops)
        if cpu.pc in self.stops[2:]:
            self.event("off")
        else:
            require(cpu.pc in self.stops[:2], "Back to Bluetooth mailbox")


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (BOARD, 4), (BOARD+92, 1),
                                  (MODE, 4), (0x28000, 0x3f00), (FRAME, FRAME_SIZE)), Bluetooth)
    for cpu in pair.both:
        cpu.launch()
        cpu.store(BOARD, bytes(4))
        cpu.store(MODE, bytes(4))
    rng = Random(0x1E0B4C6)
    modes = 15, 18, 19, 20, 0

    def initial(mode):
        data = bytearray(5924)
        data[46], data[92] = 0xFF, mode
        data[626:648] = rng.randbytes(22)
        data[732:820] = rng.randbytes(88)
        data[1565:1644] = rng.randbytes(79)
        data[4364:4676] = rng.randbytes(312)
        return data

    def deliver(code, data, record=bytes(4), result=13, *, local_handle=False):
        for cpu in pair.both:
            cpu.mode_record = record
            cpu.store(CONTROLLER, data)
            cpu.deliver(code, result)
        try:
            pair.check("bluetooth_task")
            a, b = pair.both
            require(a.events == b.events, f"Task effects {a.events} != {b.events}")
            if local_handle:
                delay, packet, post = a.events[-3:]
                require(delay == ("delay", 1) and post == ("post", b"btmainstack", OFF, 0, 0),
                        "Flashplay shutdown order")
                expected = b"\x06\x04\x03" + (FRAME & 0xFFFF).to_bytes(2, "little") + b"\x13"
                require(packet == ("hci", 1, expected), "Disconnect command uses outgoing copy")
                for cpu in pair.both:
                    require(cpu.load(FRAME, 2) == data[194:196], "By-value LE handle")
        except AssertionError as error:
            raise AssertionError(f"Message {code:#x}, mode {data[92]}, record {record.hex()}, "
                                 f"case {pair.counts['bluetooth_task']}: {error}") from error
        return a.events

    data = initial(18)
    data[46], data[444], data[488] = 0xC6, 1, 1
    deliver(CLASSIC, data)
    for code in (MODE_CHANGE, 0x400005, 0x40000F, 0, START):
        deliver(code, initial(18), result=0 if code == START else 13)
    for mode, action, alternate in product(modes, (0, 1, 2, 3, 4, 255), (0, 1)):
        data = initial(0)
        data[41], data[61], data[150] = alternate, 2, 7
        data[360] = 0x10
        events = deliver(START, data, bytes((0x53, mode, 0x74, action)))
        require(events[:2] == [("read", 121), ("write", 121, bytes(4))], "Consume saved mode")
        if action in (2, 3):
            flags, = pair.factory.read(CONTROLLER+360, "I")
            require(flags == (0x10010 if action == 3 else 0x10), "Restored connect request")
            require(("post", b"btmainstack", CONNECT, 0, 0) in events, "Resume saved link")
        elif mode == 20 and action == 1:
            require(pair.factory.read(CONTROLLER+1326, "BB") == (1, 1), "Resume Flashplay pairing")
    # Another worker may publish a new transport and action during the
    # storage callback. The task dispatches the result of the second read.
    for saved, mode, action in ((1, 20, 3), (3, 19, 2), (2, 20, 1)):
        data = initial(15)
        data[150], data[360] = 7, 0x10
        for cpu in pair.both:
            cpu.mode_on_write = mode, action
        events = deliver(START, data, bytes((0x53, 18, 0, saved)))
        pairing = action == 1
        require(events == [("read", 121), ("write", 121, bytes(4)),
                           ("post", b"btmainstack", PAIR if pairing else CONNECT, 0, 0),
                           ("delay", 1)], "Dispatch the live action after clearing the record")
        for cpu in pair.both:
            require(cpu.mode_on_write is None and cpu.read(CONTROLLER+43, "B") ==
                    (15 if mode == 20 else 3,), "Restore profile for the live transport")
            require(cpu.read(CONTROLLER+150, "H") == (7 if pairing else 0,) and
                    cpu.read(CONTROLLER+360, "I") == (0x10010 if action == 3 else 0x10,),
                    "Keep pairing, resume and explicit reconnect distinct")
    for code, home, delay, power, selected in product((START, CABLE), (0, 1),
                                                      (0, 1, 2, 3, 248, 249, 250, 65535), (0, 1), (0, 1)):
        data = initial(19)
        data[348], data[61] = power, selected
        pack_into("<H", data, 150, delay)
        pack_into("<I", data, 288, home << 16)
        deliver(code, data)
    for mode, alternate, code in product(modes, (0, 1, 2, 255), (PAIR, CONNECT)):
        data = initial(mode)
        data[41], data[99], data[103], data[444], data[488] = alternate, 1, 1, 1, 1
        data[61], data[62], data[101], data[1327] = 2, 1, 2, 3
        deliver(code, data)
        if code == CONNECT and mode != 20:
            outgoing = mode in (18, 19) or (mode == 15 and alternate != 0)
            require(pair.factory.read(CONTROLLER+61, "BB") == (not outgoing, outgoing) and
                    pair.factory.read(CONTROLLER+154, "H") == (0 if outgoing else 200,) and
                    pair.factory.read(CONTROLLER+97, "B3xB") ==
                    (17 if outgoing else 1, not outgoing), "Classic connection direction and delay")
    for mode, flags, reports, hold, phase, power in product(
            modes, (0, 0x2080, 0x8008000), (0, 1 << 18, 1 << 19), (0, 1), (2, 3), (0, 1)):
        data = initial(mode)
        data[48], data[120], data[224], data[348], data[496] = hold, phase, 1, power, 1
        pack_into("<I", data, 288, 1 << 16)
        pack_into("<II", data, 328, flags, reports)
        pack_into("<I", data, 500, 2)
        deliver(CABLE, data)
    # USB teardown can change the live mode. The decision to check the
    # vendor session was already made before entering the USB driver.
    for mode, replacement in ((18, 19), (19, 18), (18, 18), (19, 19)):
        data = initial(mode)
        data[48], data[120], data[224] = 1, 3, 1
        pack_into("<I", data, 328, 0xA080)
        for cpu in pair.both:
            cpu.replacement_mode = replacement
            cpu.flag_history = []
        events = deliver(CABLE, data)
        require((("reset",) in events) == (mode == 18), "Mode sampled before USB teardown")
        for cpu in pair.both:
            require(cpu.flag_history == [(flags, 0) for flags in (0xA080, 0xA000, 0x8000, 0x10008000)],
                    f"USB, peer and cable flag transitions: {cpu.flag_history}")
            cpu.replacement_mode = None
            cpu.flag_history = None
    data = initial(18)
    data[48], data[120], data[224] = 1, 3, 1
    pack_into("<I", data, 332, 3 << 18)
    for cpu in pair.both:
        cpu.flag_history = []
    deliver(CABLE, data)
    for cpu in pair.both:
        require(cpu.flag_history == [(0, 3 << 18), (0, 1 << 19), (0, 0)],
                "Detach clears before suspend")
        cpu.flag_history = None
    for mode, delay, request, connected in product(modes, (0, 1, 2), (0, 1), (0, 1)):
        data = initial(mode)
        data[154], data[488] = delay, connected
        pack_into("<I", data, 360, request << 16)
        deliver(CLASSIC, data)
    for mode, interval, timeout, hid, pending in product(
            modes, (0, 1, 2, 3, 4, 6), (-1, 0, 1, 3, 5, 12), (0, 1), (0, 1)):
        data = initial(mode)
        data[47], data[49], data[96], data[97] = interval, 1, 1, 17
        data[440], data[444], data[488], data[500] = pending, hid, 1, 4
        data[121], data[128] = 0x3f, 1
        pack_into("<i", data, 364, timeout)
        deliver(CLASSIC, data)
    for mode, report, sent, done, timeout, usb in product(
            (18, 19), (0x30, 0x31, 0x3f), (0, 1, 2, 3, 7), (0, 1, 2), (0, 5), (0, 1)):
        data = initial(mode)
        data[106], data[121], data[128], data[224] = 5, report, 1, 1
        data[440], data[444], data[488], data[520] = 1, 1, 1, usb
        pack_into("<i", data, 364, timeout)
        pack_into("<II", data, 448, done, sent)
        deliver(CLASSIC, data)
    for mode, wired, charged, power, phase in product(modes, (0, 1), (0, 1), (0, 1), (2, 3)):
        data = initial(mode)
        data[120], data[348], data[496], data[516] = phase, power, wired, charged
        data[440], data[444], data[488], data[500] = 1, 1, 1, 4
        pack_into("<I", data, 328, 0x2080)
        deliver(CLASSIC, data)
    for peer, delay, dirty, wired, power in product((0, 1), (0, 1, 2), (0, 1), (0, 1), (0, 1)):
        data = initial(20)
        data[44], data[99], data[324], data[348], data[496], data[500] = delay, peer, dirty, power, wired, 4
        pack_into("<H", data, 194, rng.randrange(1, 4096))
        linked = peer or (not dirty and delay == 1)
        deliver(LE, data, local_handle=bool(linked and wired and not power))
    for case in range(1500):
        mode = rng.choice(modes)
        data = initial(mode)
        for offset in (41, 61, 62, 96, 99, 101, 103, 224, 324, 344, 348, 440,
                       444, 488, 496, 516, 520):
            data[offset] = rng.randrange(2)
        data[47], data[48] = rng.randrange(6), rng.randrange(3)
        data[49], data[63] = rng.randrange(4), rng.randrange(256)
        data[97] = rng.choice((1, 17, 0))
        data[106], data[120] = rng.randrange(9), rng.randrange(5)
        data[121] = rng.choice((0, 0x30, 0x31, 0x3f))
        data[150], data[154] = rng.choice((0, 1, 3, 249)), rng.randrange(3)
        data[194], data[44] = rng.randrange(1, 256), rng.randrange(3)
        data[448], data[452], data[500] = rng.randrange(4), rng.randrange(8), rng.choice((0, 2, 4, 7))
        for offset in (288, 328, 332, 360):
            pack_into("<I", data, offset, rng.getrandbits(32))
        code = rng.choice((START, CABLE, PAIR, CONNECT, CLASSIC, CLASSIC, LE))
        record = bytes((0x53, mode, 0, rng.randrange(1, 4))) if case & 1 else bytes(4)
        linked = data[99] or (data[44] == 1 and not (data[324] and mode == 20))
        deliver(code, data, record, local_handle=bool(code == LE and linked and data[496] and not data[348]))
    # The delayed page and the user retry take the same two snapshots
    # of the peer address. The Bluetooth task uses a longer page timeout.
    for index in range(6):
        data = initial(18)
        data[154] = 1
        pack_into("<I", data, 360, 1 << 16)
        data[626:632] = b"ABCDEF"
        for cpu in pair.both:
            cpu.store(FRAME+50, bytes(6))
            cpu.page_change = index
        events = deliver(CLASSIC, data)
        require(all(cpu.page_change is None for cpu in pair.both), "Delayed page copy")
        expected = b"FE4321" if index < 2 else b"FEDCBA"
        require(("page", expected, 1400) in events, "Peer change during delayed paging")
    # Pairing chooses the transport after resetting the peer state.
    # Reconnection has already chosen it when control_ready is cleared.
    for code, mode in product((PAIR, CONNECT), (18, 20)):
        data = initial(mode)
        data[99], data[103] = 1, 1
        replacement = 20 if mode == 18 else 18
        for cpu in pair.both:
            cpu.mode_on_clear = replacement
        events = deliver(code, data)
        require(all(cpu.mode_on_clear is None for cpu in pair.both), "Cleared peer state")
        selected = replacement if code == PAIR else mode
        require(events[-1] == ("post", b"btmainstack", LE if selected == 20 else CLASSIC, 0, 0),
                "Transport selection at peer reset")
    # Re-read the selected transport after both ROM copies.
    for mode in (15, 18, 19):
        data = initial(mode)
        for cpu in pair.both:
            cpu.mode_on_copy = 20
        events = deliver(CONNECT, data)
        require(all(cpu.mode_on_copy is None for cpu in pair.both), "Copied saved peer")
        require(events[-1] == ("post", b"btmainstack", LE, 0, 0), "Flashplay after peer copy")
    # Only bit zero requests a mode change and a motor stop. The task
    # consumes the entire byte when HID is down, including other bits.
    for pending in (0, 1, 2, 3, 128, 254, 255):
        data = initial(18)
        data[488], data[440], data[97] = 1, pending, 0x3e
        data[58:60] = bytes((103, 188))
        deliver(CLASSIC, data)
        for cpu in pair.both:
            require(cpu.read(CONTROLLER+440, "B") == (0,), "Consume HID disconnect")
            require(cpu.read(CONTROLLER+97, "B") == (17 if pending & 1 else 0x3e,),
                    "Request outgoing connection only on disconnect")
            require(cpu.read(CONTROLLER+58, "BB") == ((0, 0) if pending & 1 else (103, 188)),
                    "Motor state on disconnect")
    for peer in (0, 1):
        data = initial(20)
        data[99], data[496], data[500] = peer, 1, 4
        for cpu in pair.both:
            cpu.wake_history = []
        deliver(LE, data, local_handle=bool(peer))
        for cpu in pair.both:
            require(cpu.wake_history == [(4, 0), (7, 0), (7, 0xff00)],
                    "Publish wake mode before its delay")
            cpu.wake_history = None
    for mode, usb, source, length in ((18, 0, 1564, 12), (18, 1, 1564, 12), (19, 0, 1628, 16)):
        data = initial(mode)
        data[121], data[128], data[224] = 0x3f, 1, 1
        data[440], data[444], data[488], data[520] = 1, 1, 1, usb
        data[source:source+length] = bytes([0xa5])*length
        # Switch emits its own ID. Xbox reads the first byte from RAM.
        if mode == 19:
            data[source] = 0x21
        for cpu in pair.both:
            cpu.payload = cpu.copied = 0
            cpu.watch_report = source, length, 0x3f if mode == 18 else data[source]
        deliver(CLASSIC, data)
        require(all(not cpu.watch_report for cpu in pair.both), "Complete HID input copy")
    for delay, flags, pending in product((0, 79, 65535), (0, 1 << 24, 1 << 28), (0, 1)):
        data = initial(19)
        data[440] = pending
        pack_into("<H", data, 152, delay)
        pack_into("<I", data, 328, flags)
        deliver(OFF, data)
    # The one-shot record bypasses the mode filter applied to record 120.
    # Observe the value at dispatch, before the posted CONNECT can run.
    data = initial(19)
    for mode in range(256):
        events = deliver(START, data, bytes((0x53, mode, 0, 3)))
        require(events == [("read", 121), ("write", 121, bytes(4)),
                           ("post", b"btmainstack", CONNECT, 0, 0), ("delay", 1)],
                f"Record 121 connect action {mode}")
        require(pair.factory.read(CONTROLLER+92, "B") == (mode,),
                f"Record 121 transport byte {mode}")

    data[152] = 80
    require(deliver(OFF, data)[-1] == ("off",), "Power off after 81 ticks")
    return pair.results()
