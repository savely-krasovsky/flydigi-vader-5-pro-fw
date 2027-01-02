"""Task-level traces for startup, pairing, reconnect and wired transitions."""

from itertools import product
from random import Random

from addresses import at, field, size
from board import BOARD, CONTROLLER, MODE, PORTS, controller
from machine import RETURN, require
from test_diff_host_init import Host, put
from test_diff_kernel import KernelPair

START, CABLE, MODE_CHANGE, PAIR, CONNECT, CLASSIC, OFF, LE, LE_CONNECTED = (
    0x400000 + i for i in (1, 2, 3, 4, 7, 8, 10, 14, 15))
STACK = 0x21000
# The mailbox, the page address and the wake record of bluetooth_task are the
# last locals in its frame. What lies below them is up to the compiler.
LOCALS = 64
MAILBOX = STACK - LOCALS
PAGE_ADDRESS = STACK - 30
WAKE_RECORD = STACK - 24
STACK_PAGES = 0x28000, 0x3F00
PAIRING = at("board", "pairing")
LE_HANDLE = field("Controller.le_handle")

class Bluetooth(Host):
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
            if self.read(PAGE_ADDRESS+self.page_change, "B")[0]:
                self.store(controller("peer_address"), b"123456")
                self.page_change = None
            return steps
        if (self.flag_history is None and self.wake_history is None and
                not self.watch_report and self.mode_on_clear is None):
            return super().run(count)
        steps = super().run(1)
        if self.flag_history is not None:
            state = self.read(controller("flags"), "II")
            if not self.flag_history or self.flag_history[-1] != state:
                self.flag_history.append(state)
        if self.wake_history is not None:
            state = (*self.read(controller("pending_mode"), "I"),
                     *self.read(controller("wake_delay"), "H"))
            if not self.wake_history or self.wake_history[-1] != state:
                self.wake_history.append(state)
        if self.mode_on_clear is not None and not self.read(controller("control_ready"), "B")[0]:
            self.write(controller("mode"), "B", self.mode_on_clear)
            self.mode_on_clear = None
        if self.watch_report:
            self.step_report()
        return steps

    def step_report(self):
        source, length, first = self.watch_report
        if self.cpu.pc == self.symbols["hid_input_header"]:
            require(self.cpu.r[0] == length, "HID input report length")
            self.payload = self.cpu.r[1] + size("HidInputHeader")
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
            self.write(controller(source)+self.copied, "B", value+1)

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if dst == self.at(controller("peer_address")) and self.mode_on_copy is not None:
            require(size == 6, "Saved peer address")
            self.write(controller("mode"), "B", self.mode_on_copy)
            self.mode_on_copy = None
        return result

    def detach(self, *_):
        if self.replacement_mode is not None:
            self.write(controller("mode"), "B", self.replacement_mode)
        self.event("detach")

    def launch(self):
        self.start_stacks()
        self.hook("p33_soft_reset", lambda *_: self.event("reset"))
        self.hook("usb_disable", self.detach)

        def send(*args):
            if not self.factory:
                require(args[:2] == (0, 1), "HID reports on USB0 EP1")
                args = args[2:]
            self.event("usb", self.load(*args[:2]))

        self.hook("usb_g_ep_write", send)
        wait = self.symbols["task_wait"]
        off = self.symbols["shutdown_power_off"]
        self.stops = (wait, wait+0x2000000, off, off+0x2000000)
        for address in self.stops:
            self.cpu.add_breakpoint(address)
        # The settings writer leaves part of its local record untouched.
        self.store(MAILBOX, bytes(range(16, 16 + LOCALS)))
        self.cpu.set_reg("sp", STACK)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.pc = self.symbols["bluetooth_task"]
        self.terminated = False
        self.resume(self.cpu.pc, 2000, self.stops)
        self.frame = self.cpu.get_reg("sp")

    def page(self, address, timeout, *_):
        require(address == PAGE_ADDRESS, "Reversed page address on Bluetooth stack")
        super().page(address, timeout)

    def p33_access(self, op, address, value):
        self.event("p33", op, address, value)

    def record_read(self, key, dst, size, _):
        require((key, dst, size) == (121, self.at(MODE), 4), "Next-mode record")
        self.event("read", key)
        self.store(dst, self.mode_record)
        return size

    def record_write(self, key, src, size, _):
        if key == 121 and self.mode_on_write is not None:
            require((src, size) == (self.at(MODE), 4) and self.load(src, size) == bytes(4),
                    "Clear the next-mode word before writing it back")
            require(self.read(controller("mode"), "B") == (self.mode_record[1],) and
                    self.read(controller("restored_action"), "B") == (self.mode_record[3],),
                    "Publish saved mode and action before the record write")
            mode, action = self.mode_on_write
            self.mode_on_write = None
            self.write(controller("mode"), "B", mode)
            self.write(controller("restored_action"), "B", action)
        if key == 123:
            require((src, size) == (WAKE_RECORD, 24), "Wake settings on Bluetooth stack")
            require(self.load(src+4, 1) == bytes([60]) and
                    self.load(src+6, 18) == bytes(range(62, 80)),
                    "Reserved bytes in the wake record")
        self.event("write", key, self.load(src, size))
        return size

    def deliver(self, code, result=13):
        self.events.clear()
        cpu = self.cpu
        require(cpu.pc in self.stops[:2], "Bluetooth task waiting")
        require(cpu.get_reg("sp") == self.frame and cpu.r[0] == MAILBOX, "Bluetooth mailbox frame")
        self.write(cpu.r[0], "I", code)
        cpu.set_reg(0, result)
        cpu.pc = cpu.get_reg("rets")
        self.resume(cpu.pc, 50000, self.stops)
        if cpu.pc in self.stops[2:]:
            self.event("off")
        else:
            require(cpu.pc in self.stops[:2], "Back to Bluetooth mailbox")

    def check_local_handle(self, handle):
        """The command holds the address of its argument, so it differs between
        the images. Replace it in the trace once it is right for this one."""
        expected = b"\x06\x04\x03" + (self.frame & 0xFFFF).to_bytes(2, "little") + b"\x13"
        require(self.events[-2] == ("hci", 1, expected), "Disconnect command uses outgoing copy")
        require(self.load(self.frame, 2) == handle, "By-value LE handle")
        self.events[-2] = "disconnect", "outgoing copy"

def test_bt_main(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (BOARD, 4), (PAIRING, 1),
                                  (MODE, 4), STACK_PAGES, (MAILBOX, LOCALS)), Bluetooth)
    for cpu in pair.both:
        cpu.launch()
        cpu.store(BOARD, bytes(4))
        cpu.store(MODE, bytes(4))
    rng = Random(0x1E0B4C6)
    modes = 15, 18, 19, 20, 0
    noise = (("peer_address", 22), ("feedback.bindings[1].level", 88),
             ("report_simple.bytes[1]", 79), ("mcu", size("Controller.mcu")))

    def initial(mode, **fields):
        data = bytearray(5924)
        put(data, wake_variant=0xFF, mode=mode)
        for path, length in noise:
            start = field(f"Controller.{path}")
            data[start:start + length] = rng.randbytes(length)
        put(data, **fields)
        return data

    def deliver(code, data, record=bytes(4), result=13, *, local_handle=False):
        for cpu in pair.both:
            cpu.mode_record = record
            cpu.store(CONTROLLER, data)
            cpu.deliver(code, result)
        try:
            pair.check("bluetooth_task")
            a, b = pair.both
            if local_handle:
                for cpu in pair.both:
                    cpu.check_local_handle(data[LE_HANDLE:LE_HANDLE + 2])
            require(a.events == b.events, f"Task effects {a.events} != {b.events}")
            if local_handle:
                delay, packet, post = a.events[-3:]
                require(delay == ("delay", 1) and post == ("post", b"btmainstack", OFF, 0, 0),
                        "Flashplay shutdown order")
                require(packet == ("disconnect", "outgoing copy"), "Flashplay disconnect")
        except AssertionError as error:
            mode = data[field("Controller.mode")]
            raise AssertionError(f"Message {code:#x}, mode {mode}, record {record.hex()}, "
                                 f"case {pair.counts['bluetooth_task']}: {error}") from error
        return a.events

    data = initial(18, wake_variant=0xC6, hid_ready=1, wireless_ready=1)
    deliver(CLASSIC, data)
    # The host posts LE_CONNECTED with both flags already set. The message
    # wakes the application without starting another Flashplay tick.
    connected = initial(20, peer_state=1, wireless_ready=1, pending_mode=4)
    require(not deliver(LE_CONNECTED, connected), "Unexpected work on LE connection")
    require(pair.factory.cpu.peek(CONTROLLER, len(connected)) == connected, "LE connection state")
    for code in (MODE_CHANGE, 0x400005, 0, START):
        deliver(code, initial(18), result=0 if code == START else 13)
    for mode, action, alternate in product(modes, (0, 1, 2, 3, 4, 255), (0, 1)):
        data = initial(0, alternate_peer=alternate, wireless_selected=2, mode_delay=7,
                       mode_flags=0x10)
        events = deliver(START, data, bytes((0x53, mode, 0x74, action)))
        require(events[:2] == [("read", 121), ("write", 121, bytes(4))], "Consume saved mode")
        if action in (2, 3):
            flags, = pair.factory.read(controller("mode_flags"), "I")
            require(flags == (0x10010 if action == 3 else 0x10), "Restored connect request")
            require(("post", b"btmainstack", CONNECT, 0, 0) in events, "Resume saved link")
        elif mode == 20 and action == 1:
            require(pair.factory.read(controller("flashplay.pair"), "BB") == (1, 1),
                    "Resume Flashplay pairing")
    # Another worker may publish a new transport and action during the
    # storage callback. The task dispatches the result of the second read.
    for saved, mode, action in ((1, 20, 3), (3, 19, 2), (2, 20, 1)):
        data = initial(15, mode_delay=7, mode_flags=0x10)
        for cpu in pair.both:
            cpu.mode_on_write = mode, action
        events = deliver(START, data, bytes((0x53, 18, 0, saved)))
        pairing = action == 1
        require(events == [("read", 121), ("write", 121, bytes(4)),
                           ("post", b"btmainstack", PAIR if pairing else CONNECT, 0, 0),
                           ("delay", 1)], "Dispatch the live action after clearing the record")
        for cpu in pair.both:
            require(cpu.mode_on_write is None and cpu.read(controller("profile_mask"), "B") ==
                    (15 if mode == 20 else 3,), "Restore profile for the live transport")
            require(cpu.read(controller("mode_delay"), "H") == (7 if pairing else 0,) and
                    cpu.read(controller("mode_flags"), "I") == (0x10010 if action == 3 else 0x10,),
                    "Keep pairing, resume and explicit reconnect distinct")
    for code, home, delay, power, selected in product((START, CABLE), (0, 1),
                                                      (0, 1, 2, 3, 248, 249, 250, 65535), (0, 1),
                                                      (0, 1)):
        data = initial(19, input_power=power, wireless_selected=selected, mode_delay=delay,
                       buttons=home << 16)
        deliver(code, data)
    for mode, alternate, code in product(modes, (0, 1, 2, 255), (PAIR, CONNECT)):
        data = initial(mode, alternate_peer=alternate, peer_state=1, control_ready=1, hid_ready=1,
                       wireless_ready=1, wireless_selected=2, connect_enabled=1, incoming_link=2,
                       **{"flashplay.connect": 3})
        deliver(code, data)
        if code == CONNECT and mode != 20:
            outgoing = mode in (18, 19) or (mode == 15 and alternate != 0)
            read = pair.factory.read
            require(read(controller("wireless_selected"), "BB") == (not outgoing, outgoing) and
                    read(controller("connect_delay"), "H") == (0 if outgoing else 200,) and
                    read(controller("mode_request"), "B3xB") ==
                    (17 if outgoing else 1, not outgoing), "Classic connection direction and delay")
    for mode, flags, reports, hold, phase, power in product(
            modes, (0, 0x2080, 0x8008000), (0, 1 << 18, 1 << 19), (0, 1), (2, 3), (0, 1)):
        data = initial(mode, mode_hold=hold, usb_phase=phase, link_state=1, input_power=power,
                       wired_requested=1, buttons=1 << 16, flags=flags, report_flags=reports,
                       pending_mode=2)
        deliver(CABLE, data)
    # USB teardown can change the live mode. The decision to check the
    # vendor session was already made before entering the USB driver.
    for mode, replacement in ((18, 19), (19, 18), (18, 18), (19, 19)):
        data = initial(mode, mode_hold=1, usb_phase=3, link_state=1, flags=0xA080)
        for cpu in pair.both:
            cpu.replacement_mode = replacement
            cpu.flag_history = []
        events = deliver(CABLE, data)
        require((("reset",) in events) == (mode == 18), "Mode sampled before USB teardown")
        for cpu in pair.both:
            require(cpu.flag_history ==
                    [(flags, 0) for flags in (0xA080, 0xA000, 0x8000, 0x10008000)],
                    f"USB, peer and cable flag transitions: {cpu.flag_history}")
            cpu.replacement_mode = None
            cpu.flag_history = None
    data = initial(18, mode_hold=1, usb_phase=3, link_state=1, report_flags=3 << 18)
    for cpu in pair.both:
        cpu.flag_history = []
    deliver(CABLE, data)
    for cpu in pair.both:
        require(cpu.flag_history == [(0, 3 << 18), (0, 1 << 19), (0, 0)],
                "Detach clears before suspend")
        cpu.flag_history = None
    for mode, delay, request, connected in product(modes, (0, 1, 2), (0, 1), (0, 1)):
        deliver(CLASSIC, initial(mode, connect_delay=delay, wireless_ready=connected,
                                 mode_flags=request << 16))
    for mode, interval, timeout, hid, pending in product(
            modes, (0, 1, 2, 3, 4, 6), (-1, 0, 1, 3, 5, 12), (0, 1), (0, 1)):
        data = initial(mode, report_interval=interval, report_delay=1, input_paused_for_update=1,
                       mode_request=17, disconnect_pending=pending, hid_ready=hid,
                       wireless_ready=1, pending_mode=4, switch_mode=0x3f, switch_startup=1,
                       acl_timeout=timeout)
        deliver(CLASSIC, data)
    for mode, report, sent, done, timeout, usb in product(
            (18, 19), (0x30, 0x31, 0x3f), (0, 1, 2, 3, 7), (0, 1, 2), (0, 5), (0, 1)):
        data = initial(mode, outstanding=5, switch_mode=report, switch_startup=1, link_state=1,
                       disconnect_pending=1, hid_ready=1, wireless_ready=1, switch_usb=usb,
                       acl_timeout=timeout, acl_completed=done, acl_sent=sent)
        deliver(CLASSIC, data)
    for mode, wired, charged, power, phase in product(modes, (0, 1), (0, 1), (0, 1), (2, 3)):
        data = initial(mode, usb_phase=phase, input_power=power, wired_requested=wired,
                       charge_active=charged, disconnect_pending=1, hid_ready=1, wireless_ready=1,
                       pending_mode=4, flags=0x2080)
        deliver(CLASSIC, data)
    for peer, delay, dirty, wired, power in product((0, 1), (0, 1, 2), (0, 1), (0, 1), (0, 1)):
        data = initial(20, peer_delay=delay, peer_state=peer, profile_dirty=dirty,
                       input_power=power, wired_requested=wired, pending_mode=4)
        put(data, le_handle=rng.randrange(1, 4096))
        linked = peer or (not dirty and delay == 1)
        deliver(LE, data, local_handle=bool(linked and wired and not power))
    for case in range(1500):
        mode = rng.choice(modes)
        data = initial(mode)
        for flag in ("alternate_peer", "wireless_selected", "connect_enabled",
                     "input_paused_for_update", "peer_state", "incoming_link", "control_ready",
                     "link_state", "profile_dirty", "report_pending", "input_power",
                     "disconnect_pending", "hid_ready", "wireless_ready", "wired_requested",
                     "charge_active", "switch_usb"):
            put(data, **{flag: rng.randrange(2)})
        # The arguments draw from the generator in this order.
        put(data, report_interval=rng.randrange(6), mode_hold=rng.randrange(3),
            report_delay=rng.randrange(4), switch_divider=rng.randrange(256),
            mode_request=rng.choice((1, 17, 0)), outstanding=rng.randrange(9),
            usb_phase=rng.randrange(5), switch_mode=rng.choice((0, 0x30, 0x31, 0x3f)),
            mode_delay=rng.choice((0, 1, 3, 249)), connect_delay=rng.randrange(3),
            le_handle=rng.randrange(1, 256), peer_delay=rng.randrange(3),
            acl_completed=rng.randrange(4), acl_sent=rng.randrange(8),
            pending_mode=rng.choice((0, 2, 4, 7)), buttons=rng.getrandbits(32),
            flags=rng.getrandbits(32), report_flags=rng.getrandbits(32),
            mode_flags=rng.getrandbits(32))
        code = rng.choice((START, CABLE, PAIR, CONNECT, CLASSIC, CLASSIC, LE))
        record = bytes((0x53, mode, 0, rng.randrange(1, 4))) if case & 1 else bytes(4)
        peer, delay, dirty, wired, power = (data[field(f"Controller.{name}")] for name in (
            "peer_state", "peer_delay", "profile_dirty", "wired_requested", "input_power"))
        linked = peer or (delay == 1 and not (dirty and mode == 20))
        deliver(code, data, record,
                local_handle=bool(code == LE and linked and wired and not power))
    # The cable path samples PA15 again only while low. Neither read
    # contributes to the hold counter used by the input task.
    data = initial(19, input_power=1, pending_mode=2)
    for levels in ((1 << 15,), (0, 1 << 15)):
        for cpu in pair.both:
            cpu.reads = iter(levels)
            cpu.write(at("wake_samples"), "B", 17)
        events = deliver(CABLE, data)
        expected = [("delay", 1)] + [("input", PORTS[0])] * len(levels)
        expected.append(("post", b"btmainstack", CABLE, 0, 0))
        require(events == expected, "Cable wake sampling order")
        for cpu in pair.both:
            cpu.reads = None
            require(cpu.read(at("wake_samples"), "B") == (17,), "Keep the wake hold counter")
    # The delayed page and the user retry take the same two snapshots
    # of the peer address. The Bluetooth task uses a longer page timeout.
    for index in range(6):
        data = initial(18, connect_delay=1, mode_flags=1 << 16, peer_address=b"ABCDEF")
        for cpu in pair.both:
            cpu.store(PAGE_ADDRESS, bytes(6))
            cpu.page_change = index
        events = deliver(CLASSIC, data)
        require(all(cpu.page_change is None for cpu in pair.both), "Delayed page copy")
        expected = b"FE4321" if index < 2 else b"FEDCBA"
        require(("page", expected, 1400) in events, "Peer change during delayed paging")
    # Pairing chooses the transport after resetting the peer state.
    # Reconnection has already chosen it when control_ready is cleared.
    for code, mode in product((PAIR, CONNECT), (18, 20)):
        data = initial(mode, peer_state=1, control_ready=1)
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
        data = initial(18, wireless_ready=1, disconnect_pending=pending, mode_request=0x3e,
                       motors=bytes((103, 188)))
        deliver(CLASSIC, data)
        for cpu in pair.both:
            require(cpu.read(controller("disconnect_pending"), "B") == (0,),
                    "Consume HID disconnect")
            require(cpu.read(controller("mode_request"), "B") == (17 if pending & 1 else 0x3e,),
                    "Request outgoing connection only on disconnect")
            require(cpu.read(controller("motors"), "BB") == ((0, 0) if pending & 1 else (103, 188)),
                    "Motor state on disconnect")
    for peer in (0, 1):
        data = initial(20, peer_state=peer, wired_requested=1, pending_mode=4)
        for cpu in pair.both:
            cpu.wake_history = []
        deliver(LE, data, local_handle=bool(peer))
        for cpu in pair.both:
            require(cpu.wake_history == [(4, 0), (7, 0), (7, 0xff00)],
                    "Publish wake mode before its delay")
            cpu.wake_history = None
    for mode, usb, source, length in (
            (18, 0, "report_simple", 12), (18, 1, "report_simple", 12),
            (19, 0, "report_current", 16)):
        data = initial(mode, switch_mode=0x3f, switch_startup=1, link_state=1,
                       disconnect_pending=1, hid_ready=1, wireless_ready=1, switch_usb=usb)
        report = field(f"Controller.{source}")
        data[report:report+length] = bytes([0xa5])*length
        # Switch emits its own ID. Xbox reads the first byte from RAM.
        if mode == 19:
            data[report] = 0x21
        for cpu in pair.both:
            cpu.payload = cpu.copied = 0
            cpu.watch_report = source, length, 0x3f if mode == 18 else data[report]
        deliver(CLASSIC, data)
        require(all(not cpu.watch_report for cpu in pair.both), "Complete HID input copy")
    for delay, flags, pending in product((0, 79, 65535), (0, 1 << 24, 1 << 28), (0, 1)):
        deliver(OFF, initial(19, disconnect_pending=pending, wake_delay=delay, flags=flags))
    # The one-shot record bypasses the mode filter applied to record 120.
    # Observe the value at dispatch, before the posted CONNECT can run.
    data = initial(19)
    for mode in range(256):
        events = deliver(START, data, bytes((0x53, mode, 0, 3)))
        require(events == [("read", 121), ("write", 121, bytes(4)),
                           ("post", b"btmainstack", CONNECT, 0, 0), ("delay", 1)],
                f"Record 121 connect action {mode}")
        require(pair.factory.read(controller("mode"), "B") == (mode,),
                f"Record 121 transport byte {mode}")

    put(data, wake_delay=80)
    require(deliver(OFF, data)[-1] == ("off",), "Power off after 81 ticks")
    return pair.results()
