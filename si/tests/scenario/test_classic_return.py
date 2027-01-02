"""The SI goes back to a host that it has met: it sets the link up, opens
the two HID channels itself and later asks for sniff mode."""

from struct import unpack_from

from arm_link import BLUETOOTH, SWITCH, images
from machine import require
from test_arm_classic import ACL, LMP, signal, word
from test_classic_link import ACCEPTED, DETACH, HOST_CONTROL, SNIFF, USER, Link, detach, rest
from test_diff_classic_clock import CLOCK, STATE
from test_diff_classic_irq import MASK, TIMEOUT
from test_diff_discovery import ALARM, PAGE, SEARCH

# Link manager messages. One with a set low bit belongs to a transaction that
# the peripheral of the link began.
VERSION_REQUEST, VERSION, FEATURES_REQUEST, FEATURES = 37, 38, 39, 40
MAX_SLOT_REQUEST, TIMING_REQUEST, TIMING, SETUP_COMPLETE, HOST_CONNECTION = 46, 47, 48, 49, 51
# The version of the link manager of the host, its maker and its build.
VERSION_OF_HOST = bytes.fromhex("08 34 12 11 22")
ESCAPE, ACCEPTED_EXTENDED, PACKET_TYPES = 127, 1, 11
# The kind of an event of the controller among what a frame gives out, the
# event of a search that timed out, and the place of the address in it.
HCI_EVENT, SEARCH_TIMEOUT, SEARCH_ADDRESS = 4, 0xEF, (5, 11)
# Signals of L2CAP.
CONNECT, CONNECTED, CONFIGURE, CONFIGURED, DISCONNECT = 2, 3, 4, 5, 6
INFORMATION, INFORMED = 10, 11
# The identifier of the request of the host that closes a channel.
CLOSING = 0x20
# The result of a connection that the host has no room for.
NO_RESOURCES = 4
HID_CONTROL = 17
# Frames until both channels are open, until the SI has asked for sniff mode,
# from a refusal to the next page, and from the start to the second page of
# a host that does not answer.
SETUP, SNIFF_WAIT, RETRY, SILENCE = 30, 200, 80, 1040


class Host:
    """A host that answers what the SI asks of it."""

    def __init__(self, radio, refusals, closes):
        self.radio = radio
        # The host closes the control channel once both are open.
        self.closes = closes
        self.control = None
        self.queue = []
        # The channel of the SI for each channel of the host.
        self.channels = {}
        # Requests for the control channel that are still to be refused.
        self.refusals = refusals
        self.sniffs = False
        # The SI has detached, and its link is on the way out.
        self.left = False

    def serve(self):
        """One exchange: the next answer goes out, and what the SI sends gets
        its own."""
        radio = self.radio
        if self.queue:
            kind, data = self.queue.pop(0)
            radio.exchange(data, llid=kind)
        else:
            radio.exchange()
        for kind, data in radio.transfers[-1]:
            if kind == LMP:
                self.manage(data)
            elif data[2:4] == b"\x01\x00":
                self.signal(data[4], data[5], data[8:])

    def manage(self, data):
        opcode, peripheral = data[0] >> 1, data[0] & 1
        answer = self.queue.append
        if opcode == FEATURES_REQUEST:
            answer((LMP, bytes((FEATURES << 1,)) + bytes(8)))
        elif opcode == VERSION_REQUEST:
            answer((LMP, bytes((VERSION << 1,)) + VERSION_OF_HOST))
        elif opcode == HOST_CONNECTION:
            answer((LMP, bytes((ACCEPTED << 1, HOST_CONNECTION))))
        elif opcode == ESCAPE and data[1] == PACKET_TYPES:
            answer((LMP, bytes((ESCAPE << 1, ACCEPTED_EXTENDED, ESCAPE, PACKET_TYPES))))
        elif opcode == TIMING_REQUEST:
            answer((LMP, bytes((TIMING << 1, 250, 10))))
        elif opcode == MAX_SLOT_REQUEST:
            answer((LMP, bytes((ACCEPTED << 1, MAX_SLOT_REQUEST))))
            # The host has nothing of its own to ask for.
            answer((LMP, bytes((SETUP_COMPLETE << 1 | 1,))))
        elif opcode == SNIFF:
            answer((LMP, bytes((ACCEPTED << 1 | peripheral, SNIFF))))
            self.sniffs = True
        elif opcode == DETACH:
            self.left = True

    def signal(self, code, identifier, data):
        answer = self.queue.append
        if code == CONNECT:
            service, channel = unpack_from("<HH", data)
            if service == HID_CONTROL and self.refusals:
                self.refusals -= 1
                answer((ACL, signal(CONNECTED, identifier, 0, channel, NO_RESOURCES, 0)))
                return
            mine = HOST_CONTROL + len(self.channels)
            self.channels[mine] = channel
            if service == HID_CONTROL:
                self.control = mine
            answer((ACL, signal(CONNECTED, identifier, mine, channel, 0, 0)))
            answer((ACL, signal(CONFIGURE, 0x10 + len(self.channels), channel, 0)))
        elif code == CONFIGURE:
            mine, = unpack_from("<H", data)
            answer((ACL, signal(CONFIGURED, identifier, self.channels[mine], 0, 0)))
            if self.closes and mine != self.control:
                # The SI has configured the second channel, and the host
                # takes the first away. The SI gives the link up and opens
                # both anew on the next.
                self.closes = False
                answer((ACL, signal(DISCONNECT, CLOSING, self.channels[self.control],
                                    self.control)))
                self.channels = {}
        elif code == INFORMATION:
            answer((ACL, signal(INFORMED, identifier, unpack_from("<H", data)[0], 0, 0x280, 0)))


def follow(radio, host, frames, silent):
    """Frames in which the host serves the link while there is one. It lets
    the first pages of the SI pass, as many as silent says, and answers the
    next. A search of the SI for a console is never answered here."""
    si = radio.si
    pages, paging = 0, False
    for _ in range(frames):
        if word(si, STATE) != si.at(STATE):
            paging = False
            if host.left:
                radio.tick()
            else:
                host.serve()
                if host.left:
                    # The SI waits for its last packet to leave the air, by
                    # a clock that has to run meanwhile.
                    now = si.regs[CLOCK]
                    si.reads[CLOCK] = list(range(now, now + 64))
            continue
        host.left = False
        request = word(si, PAGE)
        if request and not paging:
            pages += 1
            if pages > silent:
                radio.page()
        paging = bool(request)
        radio.tick()
        # Nobody answers: the time of the radio runs on to its next alarm.
        if si.regs[MASK] & TIMEOUT and (request or word(si, SEARCH)) and \
                word(si, STATE) == si.at(STATE):
            now = si.regs[ALARM]
            si.reads[CLOCK] = list(range(now, now + 24))
            radio.fire(TIMEOUT, now)
            si.reads.clear()


def without_address(event):
    """The event that ends a search without an answer takes its address from
    the start of memory, where the vectors of the image are. Those differ
    with the layout of the image."""
    kind, data = event
    if kind == HCI_EVENT and data[0] == SEARCH_TIMEOUT:
        first, last = SEARCH_ADDRESS
        return kind, data[:first] + bytes(last - first) + data[last:]
    return event


def first(main, source, mode):
    """Meet the host, and keep what the SI stores about it."""
    radio = Link(main, source, mode, None)
    radio.connect(False)
    radio.hid()
    radio.close(False)
    return radio.si.contents()


def run(main, source, mode, retained, silent, refusals, deaf=0, closes=False):
    """The host lets the first pages pass, as many as silent says, or refuses
    the control channel that many times. After a refusal it can let pages
    pass as well, as many as deaf says."""
    radio = Link(main, source, mode, retained)
    si = radio.si
    host = Host(radio, refusals, closes)
    if not silent:
        radio.connect(True)
        host.manage(bytes((HOST_CONNECTION << 1,)))
    follow(radio, host, SILENCE*(silent + deaf) + SETUP + SNIFF_WAIT + RETRY*(refusals + closes),
           silent + deaf)
    if mode == BLUETOOTH and refusals:
        # Only on a console does the SI try again after a refusal.
        require(not host.channels and not host.sniffs, "No channel after the refusal")
    else:
        require(len(host.channels) == 2, "Both HID channels opened by the SI")
        require(host.sniffs, "The SI asked for sniff mode")
    radio.exchange(detach(USER))
    off = rest(radio, False)
    return dict(requests=si.requests, replies=radio.link.bus.replies,
                events=[[without_address(event) for event in frame] for frame in radio.events],
                radio=radio.transfers, nor=si.contents(), off=off)


def test_classic_return(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    saved = {mode: (first(main, factory, mode), first(main, image, mode))
             for mode in (BLUETOOTH, SWITCH)}
    for mode in (BLUETOOTH, SWITCH):
        for silent, refusals in ((0, 0), (0, 1), (1, 0)):
            original = run(main, factory, mode, saved[mode][0], silent, refusals)
            rebuilt = run(main, image, mode, saved[mode][1], silent, refusals)
            for key, expected in original.items():
                require(rebuilt[key] == expected,
                        f"Classic return {key} {mode.mode} {silent} {refusals}")
    # A console that refuses and then is away for a page, and one that closes
    # the control channel under the SI.
    for name, how in (("refuses and leaves", dict(refusals=1, deaf=1)),
                      ("closes", dict(refusals=0, closes=True))):
        original = run(main, factory, SWITCH, saved[SWITCH][0], 0, **how)
        rebuilt = run(main, image, SWITCH, saved[SWITCH][1], 0, **how)
        for key, expected in original.items():
            require(rebuilt[key] == expected, f"Classic return {key} of a console that {name}")
