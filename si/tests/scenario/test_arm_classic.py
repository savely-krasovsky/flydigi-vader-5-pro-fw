"""Exercise a Classic HID session through Main, the SI scheduler and the radio IRQs."""

from struct import pack

from addresses import at, field, size
from arm_link import BLUETOOTH, HOME, MENU, SWITCH, MainLink, images
from board import controller
from files import entry
from machine import require
from nor import VM_DATA
from rumble import LEVELS
from test_diff_activity import TIMER
from test_diff_classic_clock import CLOCK, IRQ, SLOTS, STATE
from test_diff_classic_irq import CLEAR, GOOD, MASK, RX, STATUS, TIMEOUT, fhs
from test_diff_discovery import ALARM, INQUIRY_SCAN, PAGE, PAGE_SCAN, PEER, SEARCH
from test_diff_exchange import EXCHANGE

ACL, LMP = 2, 3
# The directions in the mask of Main, and the report of each of the eight
# that a pad can hold, clockwise from up.
UP, RIGHT, DOWN, LEFT = (1 << bit for bit in range(4))
HATS = {UP: 1, UP | RIGHT: 2, RIGHT: 3, RIGHT | DOWN: 4, DOWN: 5, DOWN | LEFT: 6, LEFT: 7,
        LEFT | UP: 8}
RX_IRQ = 27


def word(si, address):
    return si.read(address, "I")[0]


def channel(cid, data):
    return pack("<HH", len(data), cid) + data


def signal(code, identifier, *params):
    payload = pack("<" + "H"*len(params), *params)
    return channel(1, pack("<BBH", code, identifier, len(payload)) + payload)


class Classic:
    """The peer exchanges packets with the two banks selected by the BR23."""

    # The directions and the triggers that the last exchange held.
    keys, triggers = 0, (0, 0)
    # While a stick is off its centre the two images vouch for each other.
    moved = False

    def __init__(self, main, source, mode, retained):
        self.mode = mode
        self.peer = PEER if mode == BLUETOOTH else PEER[::-1]
        self.link = link = MainLink(main, source)
        if mode == BLUETOOTH:
            link.default_global()
        reset = link.start(mode, retained is not None, retained=retained)
        require(reset == (retained is None), "Classic pairing request")
        self.events = []
        if reset:
            self.events.append(link.restart(mode, cable=False))
        self.si = link.si
        # Wait for the ARM client to resume polling after the P33 restart.
        # A saved Switch peer starts a search after an initial delay.
        frames = 2 if mode == BLUETOOTH else 16
        for _ in range(91 if reset else frames):
            self.tick()
        self.transfers = []
        self.bank = 0

    def tick(self, keys=0):
        link = self.link
        ms = link.elapse()
        self.pressed = (ms // 10) & 1  # Main A
        link.controls.sample((self.pressed << 4) | keys, self.triggers, None)
        result = link.poll()
        self.events.append(link.si.next_frame())
        return result

    def fire(self, flags, now):
        si = self.si
        require(si.regs[MASK] & flags, "Classic IRQ enabled")
        si.regs[CLOCK] = now
        si.regs[STATUS] = flags
        si.regs[CLEAR] = 0
        self.events.append(si.preempt_input(RX_IRQ))
        require(si.regs[CLEAR] & flags, "Classic IRQ acknowledged")
        si.regs[STATUS] = 0

    def receive(self, now, kind, data=b"", *, bank=0, bit=110, llid=0):
        si, frame = self.si, self.frame
        if data:
            offset, = si.read(frame+field(f"RadioFrame.rx_pointer[{bank}]"), "H")
            require(offset < 0x8000, "Enabled RX bank")
            si.store(EXCHANGE + offset, data)
        si.write(frame+field("RadioFrame.rx_toggle"), "BB", bank ^ 1, bank)
        si.write(frame+field(f"RadioFrame.rx_status[{bank}]"), "H", GOOD | kind)
        si.write(frame+field(f"RadioFrame.rx_header[{bank}]"), "H", (len(data) << 3) | llid)
        si.write(frame+field("RadioFrame.rx_clock_low"), "I", now)
        si.write(frame+field("RadioFrame.rx_bit"), "H", bit)
        si.write(frame+field(f"RadioFrame.rx_control[{bank}]"), "B", 1)
        self.fire(RX, now)

    def listen(self):
        si = self.si
        scan = word(si, PAGE_SCAN)
        require(scan and word(si, INQUIRY_SCAN), "Pending inquiry and page scans")
        # Let the inquiry window expire. The activity timer selects the
        # page scan on its own slot, using the deadline set by the guest.
        self.fire(TIMEOUT, si.regs[ALARM])
        slot, = si.read(TIMER, "B")
        require(si.regs[SLOTS] & (1 << slot), "Activity timer armed")
        now = si.regs[SLOTS+4+4*slot]
        si.regs[CLOCK] = now
        si.regs[SLOTS] |= 1 << (16+slot)
        self.events.append(si.preempt_input(IRQ))
        require(si.read(scan+field("PageScan.state"), "B") == (2,), "Active page scan")
        self.frame = word(si, scan+field("PageScan.frame"))
        self.receive(now+1, 0)
        self.receive(now+2, 2, fhs(self.peer), bank=1)
        self.receive(now+3, 1)

    def page(self):
        si = self.si
        request = word(si, PAGE)
        require(request and any(kind == 1 and data[:9] == b"\x05\x04\x0d" + self.peer
                                for batch in self.events for kind, data in batch),
                "HCI Create Connection for saved Xbox peer")
        self.frame = word(si, request+field("Page.frame"))
        self.fire(TIMEOUT, si.regs[ALARM])
        for i in range(3):
            self.receive(si.regs[CLOCK]+1, 0, bank=i & 1)

    def search(self):
        si = self.si
        request = word(si, SEARCH)
        require(request and si.load(request+field("RandomPage.remote.peer"), 6) == self.peer,
                "Saved Switch peer")
        self.frame = word(si, request+field("RandomPage.frame"))
        self.receive(12, 0, bit=83)
        # The vendor discovery reply puts its 27-bit clock at bit 106.
        reply = b"\x05" + self.peer + bytes(6) + pack("<I", 0x54321 << 2) + b"\0"
        self.receive(13, 0, reply, bank=1)
        now = si.regs[ALARM]
        si.reads[CLOCK] = list(range(now, now+24))
        self.fire(TIMEOUT, now)
        si.reads.clear()

    def exchange(self, data=b"", *, llid=LMP, keys=0, triggers=(0, 0), status=None):
        si, frame, bank = self.si, self.frame, self.bank
        # Complete any previous transmissions and alternate RX banks.
        si.write(frame+field("RadioFrame.tx_control"), "BB", 1, 1)
        # RSSI within the power control dead band.
        si.write(frame+field("RadioFrame.primary.rssi[2]"), "H", 16)
        self.receive(si.regs[CLOCK]+2, 3 if data else 0, data, bank=bank, llid=llid if data else 0)
        packets = []
        for index in (bank, bank ^ 1):
            if si.read(frame+field(f"RadioFrame.tx_control[{index}]"), "B")[0] & 1:
                continue
            offset, = si.read(frame+field(f"RadioFrame.tx_pointer[{index}]"), "H")
            header, = si.read(frame+field(f"RadioFrame.tx_header[{index}]"), "H")
            packets.append((header & 3, si.load(EXCHANGE+offset, (header >> 3) & 1023)))
        reports = [p for kind, p in packets if kind == ACL and p[2:5] == b"\x51\x00\xa1"]
        if status is not None:
            expected = channel(0x51, bytes((0xA1, 2, status)))
            require(reports[:1] == [expected], "Home status before the regular Xbox report")
            reports = reports[1:]
        for packet in reports:
            self.check_input(packet)
        self.transfers.append(packets)
        self.bank ^= 1
        # The reports above came from the sample of the tick before. Only now
        # do the controls of this exchange replace it.
        self.keys, self.triggers = keys, triggers
        return self.tick(keys)

    def check_input(self, packet):
        if self.moved:
            return
        # At the radio IRQ, the latest Main sample is the one from tick().
        axes = (0x8080, 0x7f7f) * 2
        if self.mode == BLUETOOTH:
            # The report counts the directions from one and widens a trigger
            # to ten bits.
            hat = HATS.get(self.keys & 15, 0)
            left, right = (level << 2 for level in self.triggers)
            report = pack("<B6HBH", 1, *axes, left, right, hat, self.pressed)
        else:
            report = pack("<BHB4H", 0x3f, self.pressed << 1, 8, *axes)
        require(packet == channel(0x51, b"\xa1" + report), "Mapped Main input over Classic")

    def connect(self, reconnect):
        si = self.si
        master = reconnect and self.mode == BLUETOOTH
        if not reconnect:
            self.listen()
        elif master:
            self.page()
        else:
            self.search()
        owner = word(si, STATE)
        require(owner != si.at(STATE) and word(si, owner+field("RadioLink.frame")) == self.frame and
                si.load(owner+field("RadioLink.address"), 6) == self.peer,
                "Radio frame transferred to peer")
        self.tick()
        require(si.read(at("connections", "[0].handle"), "H") == (0x30,) and
                si.read(at("connections", "[0].role"), "B") == (int(not master),),
                "Classic handle and role")
        version = bytes.fromhex("08 34 12 11 22")
        if master:
            self.exchange()
            self.exchange(b"\x50" + bytes(8))
            self.exchange(b"\x4c" + version)
            self.exchange()
            require(self.transfers[-1] == [(LMP, b"\x66")], "Outgoing host connection request")
            return
        self.exchange(b"\x4e" + bytes(8))
        self.exchange(b"\x4a" + version)
        self.exchange(b"\x66")
        self.exchange()
        require(self.transfers[-1] == [(LMP, b"\x06\x33"), (LMP, b"\x63")],
                "Host request accepted, setup complete")
        self.exchange(b"\x62")
        require((4, b"\x03\x0b\x00\x30\x00" + self.peer + b"\x01\x00") in self.events[-1],
                "HCI Connection Complete")
        self.exchange()

    def hid(self):
        send = self.exchange
        send(signal(10, 1, 2), llid=ACL)  # Extended features
        send()
        require(self.transfers[-1] == [(ACL, signal(11, 1, 2, 0, 0x280, 0))],
                "L2CAP extended features")
        for index, service in enumerate((17, 19)):  # HID control and interrupt
            local, remote = 0x40 + index, 0x50 + index
            identifier = 2 + 2*index
            send(signal(2, identifier, service, remote), llid=ACL)
            send()
            require(self.transfers[-1] == [(ACL, signal(3, identifier, local, remote, 0, 0))],
                    "L2CAP connection response")
            send()
            require(self.transfers[-1] == [(ACL, signal(4, index+1, remote, 0, 0x201, 800))],
                    "L2CAP configuration request")
            send(signal(4, identifier+1, local, 0), llid=ACL)
            send(signal(5, index+1, local, 0, 0), llid=ACL)
            response = signal(5, identifier+1, remote, 0, 0, 0x201, 672)
            require(self.transfers[-1] == [(ACL, response)],
                    "L2CAP configuration response")
            send()
            send()
        send()
        self.feedback()

    def feedback(self):
        send = self.exchange
        report = (bytes.fromhex("a2 03 0f 00 00 50 50 20 00 01") if self.mode == BLUETOOTH
                  else bytes.fromhex("a2 10 00 80 40 41 40 80 40 41 40"))
        send(channel(0x41, report), llid=ACL)
        for index in range(34):
            result = send()
            levels, mapped, duty = b"\xcc\xcc", bytes((141, 179)), (109, 206)
            if self.mode == SWITCH:
                if index >= 20:
                    levels, mapped, duty = bytes(2), bytes(2), (255, 0)
                elif index >= 10:
                    levels, mapped, duty = b"\xfe\xfe", bytes((152, 193)), (103, 213)
                elif index >= 5:
                    levels, mapped, duty = b"\xcc\xfe", bytes((141, 193)), (109, 213)
            require(self.si.load(at("main_tx", "payload[8]"), 2) == result[9:11] == levels,
                    f"Wireless motors {index} {result.hex()}")
            if index == (19 if self.mode == SWITCH else 29):
                timers = self.si.load(controller("rumble.timeout"), 2)
                require(timers == self.si.load(LEVELS, 2) == bytes(2),
                        "Both internal motor timers expired")
            self.link.controls.grips(mapped, duty)
        reports = [data for packets in self.transfers for kind, data in packets
                   if kind == ACL and data[2:5] == b"\x51\x00\xa1"]
        require(len(reports) == (37 if self.mode == BLUETOOTH else 24), "Wireless input count")
        # In Xbox mode the SPI levels outlive both timers. Stop explicitly.
        if self.mode == BLUETOOTH:
            send(channel(0x41, b"\xa2\x03\x0f" + bytes(7)), llid=ACL)
            require(send()[9:11] == bytes(2), "Xbox motor stop")
            self.link.controls.grips(bytes(2), (255, 0))

    def home(self):
        # Each exchange drains the previous tick before sampling the keys.
        # A two-tick press sends report 2 with one, then zero on release.
        send = self.exchange
        send()
        send(keys=HOME)
        send(keys=HOME)
        send(status=1)
        require(len(self.transfers[-1]) == 2, "Home status and input in separate DMA banks")
        send(status=0)
        send()
        # At ten ticks SI sends zero even before release, then repeats it.
        for tick in range(10):
            send(keys=HOME, status=1 if tick == 2 else None)
        send(status=0)
        send(status=0)
        send()
        # Menu blocks the second Home sample in Main. No status is sent.
        send(keys=HOME)
        send(keys=HOME | MENU)
        send()
        send()

    def pad(self):
        """Each direction of the pad, then the triggers part of the way."""
        send = self.exchange
        for keys in HATS:
            send(keys=keys)
        send(keys=UP | DOWN)
        for triggers in ((1, 0), (0, 2), (127, 63), (0, 0)):
            send(triggers=triggers)
        send()
        # A different place for each axis tells the left stick from the right.
        self.moved = True
        for sticks in ((-20000, 9000, 14000, -30000), (0, 0, 0, 0)):
            self.link.controls.put("controls.sticks", pack("<4h", *sticks))
            for _ in range(3):
                send()
        self.moved = False

    def close(self, reconnect):
        si = self.si
        # A reconnect ends during setup. On the first connection the peer
        # closes the active HID link. The controller yields during teardown.
        master = reconnect and self.mode == BLUETOOTH
        self.exchange(b"\x0f\x13" if master else b"\x0e\x13")
        # The BR23 waits for the active descriptor to leave the air before
        # releasing it. Advance the native clock on successive latches.
        now = si.regs[CLOCK]
        si.reads[CLOCK] = list(range(now, now+64))
        for _ in range(64):
            self.tick()
        require(word(si, STATE) == si.at(STATE) and
                si.read(at("connections", "[0].handle"), "H") == (0,),
                "Classic link and handle released")
        event = b"\x03\x0b\x13\0\0" + self.peer + b"\x01\0" if master else b"\x05\x04\0\x30\0\x13"
        require(any((4, event) in batch for batch in self.events[-64:]), "HCI close event")


def run(main, source, mode, retained):
    radio = Classic(main, source, mode, retained)
    si = radio.si
    before = si.contents()
    peers = bytearray(si.load(controller("peers"), size("Controller.peers")))
    reconnect = retained is not None
    radio.connect(reconnect)
    if not reconnect:
        radio.hid()
        if mode == BLUETOOTH:
            radio.home()
            radio.pad()
    radio.close(reconnect)
    if reconnect:
        require(retained == before == si.contents(), "Reconnect changed NOR")
    else:
        # Incoming HID configuration keeps a one-filled marker in the
        # synthetic peer record. Only the selected slot changes.
        slot = size("ClassicPeer")*mode.slot
        selected = bytes([1])*16 + radio.peer[::-1]
        peers[slot:slot+len(selected)] = selected
        profile = entry(120, bytes((0x53, mode.si_mode, 0, 0)))
        records = entry(126, bytes(52)) + entry(116, selected) + profile + entry(119, peers)
        require(si.load(VM_DATA+80, len(records)) == records, "Saved peer, profile and slots")
    return dict(requests=si.requests, replies=radio.link.bus.replies, events=radio.events,
                radio=radio.transfers, nor=si.contents())


def test_arm_classic(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    for mode in (BLUETOOTH, SWITCH):
        saved = [None, None]
        for reconnect in (False, True):
            original = run(main, factory, mode, saved[0])
            rebuilt = run(main, image, mode, saved[1])
            for key, expected in original.items():
                require(rebuilt[key] == expected, f"Classic {key} {mode.mode} {reconnect}")
            saved = [original["nor"], rebuilt["nor"]]
