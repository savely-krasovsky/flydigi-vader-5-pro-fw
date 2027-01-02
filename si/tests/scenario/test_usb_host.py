"""Ask the pad everything that a USB host can ask on the control endpoint."""

from collections import namedtuple
from struct import pack

from addresses import field
from board import controller
from machine import require
from test_diff_endpoint import TX as CSR
from test_diff_input_loop import TimedInputLoop
from test_diff_usb_irq import IRQ
from usb import ADDRESS, CONTROL, IO

IN, OUT = 0x80, 0
# Events of the bus, and what the control endpoint says of a transfer.
SUSPEND, RESUME, RESET = 1, 2, 4
RX_READY, SENT_STALL, SETUP_END = 1, 4, 16
DEVICE, INTERFACE, ENDPOINT = 0, 1, 2
CLASS, VENDOR = 0x20, 0x40
# The standard requests, and the kinds of descriptor in the high byte of the value.
GET_STATUS, CLEAR_FEATURE, SET_FEATURE, SET_ADDRESS = 0, 1, 3, 5
GET_DESCRIPTOR, SET_DESCRIPTOR = 6, 7
GET_CONFIGURATION, SET_CONFIGURATION, GET_INTERFACE, SET_INTERFACE, SYNCH_FRAME = 8, 9, 10, 11, 12
DEVICE_DESCRIPTOR, CONFIGURATION, STRING = 0x100, 0x200, 0x300
HID_DESCRIPTOR, REPORT_DESCRIPTOR, PHYSICAL = 0x2100, 0x2200, 0x2300
# The requests of the HID class, and the kinds of report in the high byte.
GET_REPORT, GET_IDLE, GET_PROTOCOL, SET_REPORT, SET_IDLE, SET_PROTOCOL = 1, 2, 3, 9, 10, 11
INPUT, OUTPUT_REPORT, FEATURE = 0x100, 0x200, 0x300
# The vendor requests of an XInput pad, and of the system that looks for it.
XINPUT_STATE, COMPATIBLE_ID = 1, 0x90
# The phases of a control transfer in the device.
IDLE, DATA_OUT, ADDRESS_PENDING = 0, 2, 4
# What of the pad the scenario reads after each step, with the size of each.
STATE = (("mode", 1), ("mode_hold", 1), ("flags", 4), ("report_flags", 4), ("link_state", 1),
         ("usb_phase", 1), ("motors", 2), ("rumble", 13), ("saved_options", 2),
         ("profile_dirty", 1), ("local_address", 6), ("peer_address", 6), ("link_key", 16),
         ("usb_idle", 4), ("hid_ready_mask", 1), ("hid_bank", 1), ("hid_mailbox", 128))

# The standard requests of chapter 9, with lengths on both sides of each reply.
STANDARD = [(IN, GET_DESCRIPTOR, DEVICE_DESCRIPTOR, 0, 18),
            (IN, GET_DESCRIPTOR, DEVICE_DESCRIPTOR, 0, 9),
            (IN, GET_DESCRIPTOR, CONFIGURATION, 0, 9), (IN, GET_DESCRIPTOR, CONFIGURATION, 0, 255),
            (IN, GET_DESCRIPTOR, CONFIGURATION, 0, 32), (IN, GET_DESCRIPTOR, 0x600, 0, 10),
            (IN, GET_DESCRIPTOR, 0x700, 0, 255), (IN, GET_DESCRIPTOR, 0x500, 0, 9),
            (IN, GET_DESCRIPTOR, 0xf00, 0, 5),
            *((IN, GET_DESCRIPTOR, STRING | index, 0x409 if index else 0, length)
              for index in range(11) for length in (2, 255)),
            (IN, GET_DESCRIPTOR, STRING | 0xee, 0, 18),
            (IN, GET_STATUS, 0, 0, 2), (IN | INTERFACE, GET_STATUS, 0, 0, 2),
            *((IN | ENDPOINT, GET_STATUS, 0, endpoint, 2)
              for endpoint in (0, 0x80, 0x81, 1, 2, 0x82, 3, 0x83, 0x84)),
            *((ENDPOINT, command, 0, endpoint, 0)
              for command in (CLEAR_FEATURE, SET_FEATURE) for endpoint in (0, 0x80, 0x81, 2)),
            *((OUT, command, feature, 0, 0)
              for command in (CLEAR_FEATURE, SET_FEATURE) for feature in (1, 2)),
            (IN, GET_CONFIGURATION, 0, 0, 1), (OUT, SET_DESCRIPTOR, DEVICE_DESCRIPTOR, 0, 0),
            (IN | INTERFACE, GET_INTERFACE, 0, 0, 1), (IN | INTERFACE, GET_INTERFACE, 0, 0, 0),
            (INTERFACE, SET_INTERFACE, 0, 0, 0), (INTERFACE, CLEAR_FEATURE, 0, 0, 0),
            (IN, SYNCH_FRAME, 0, 0, 2), (OUT, SET_ADDRESS, 128, 0, 0)]
# The descriptors and the requests of the HID class, for each interface.
HID = [*((IN | INTERFACE, GET_DESCRIPTOR, kind, interface, length)
         for interface in range(5) for kind in (HID_DESCRIPTOR, REPORT_DESCRIPTOR, PHYSICAL)
         for length in (9, 255)),
       (IN | INTERFACE, GET_DESCRIPTOR, REPORT_DESCRIPTOR, 0, 187),
       *((IN | CLASS | INTERFACE, GET_REPORT, kind, 0, length)
         for kind in (INPUT, OUTPUT_REPORT, FEATURE, FEATURE | 0xf5) for length in (8, 9, 64, 65)),
       *((IN | CLASS | INTERFACE, command, kind, interface, 8)
         for interface in (1, 2) for command, kind in ((GET_REPORT, INPUT), (GET_IDLE, 0))),
       (IN | CLASS | INTERFACE, GET_IDLE, 0, 0, 1), (IN | CLASS | INTERFACE, GET_PROTOCOL, 0, 0, 1),
       (CLASS | INTERFACE, SET_IDLE, 0, 0, 0), (CLASS | INTERFACE, SET_PROTOCOL, 1, 0, 0)]
XINPUT = [*((IN | VENDOR | recipient, XINPUT_STATE, kind, 0, length)
            for recipient in (DEVICE, INTERFACE) for kind in (0x000, 0x100, 0x200)
            for length in (4, 20, 255, 0x108)),
          *((IN | VENDOR | recipient, COMPATIBLE_ID, 0, index, length)
            for recipient in (DEVICE, INTERFACE) for index in (0, 4, 5)
            for length in (16, 40, 255)),
          (IN | VENDOR, 2, 0, 0, 8), (VENDOR | INTERFACE, XINPUT_STATE, 0, 0, 0)]
# SET_REPORT with its data: the motors on both sides of the threshold of the
# strong one, the mode, the address and the pairing. An address that starts
# with 55 aa is the one of the vendor's tool, which clears the unsaved mark.
# The last report has no data stage, so the pad reads what the one before it left.
REPORTS = [(OUTPUT_REPORT | 1, bytes((0, 0, 1, 0, 200, 0, 0, 0))),
           (OUTPUT_REPORT | 1, bytes((0, 0, 0, 0, 63, 0, 0, 0))),
           (OUTPUT_REPORT | 1, bytes((0, 0, 0, 0, 64, 0, 0, 0))),
           (OUTPUT_REPORT | 1, bytes((1, 0, 9, 0, 99, 0, 0, 0))),
           (FEATURE | 0xf4, bytes((0xf4, 11))), (FEATURE | 0xf4, bytes((0xf4, 2))),
           (FEATURE | 0xf5, bytes.fromhex("f5 00 11 22 33 44 55 66")),
           (FEATURE | 0xf5, bytes.fromhex("f5 00 55 aa 8a 44 55 66")),
           (FEATURE | 0x13, bytes((0x13,)) + bytes(range(1, 7)) + bytes(range(0x40, 0x50))),
           (FEATURE, bytes(8)), (OUTPUT_REPORT | 1, b"")]
# Reports on the OUT endpoint, in groups that arrive between two ticks of the task.
OUTPUT = ((bytes([0, 8, 0, 80, 150, 0, 0, 0]),),
          (bytes([0, 8, 0, 1, 2, 0, 0, 0]), bytes([0, 8, 0, 3, 4, 0, 0, 0])),
          (bytes([0, 8, 0, 0, 0, 0, 0, 0]), bytes([0, 8, 0, 90]), bytes([0, 8, 0, 7, 7, 7, 7, 7])),
          (bytes(range(64)),), (b"",))

Step = namedtuple("Step", "reply state phase resets fields writes registers waits receiving io "
                          "control")


class Host(TimedInputLoop):
    """The host side of the control endpoint. The pad answers in its interrupt.

    The test binds the port as the comparison of the input loop does: the
    code that opens it when the cable arrives does not run here.
    """

    def __init__(self, image):
        super().__init__(**image)
        # A restart of the chip ends the session.
        self.resets = 0
        self.waits = []
        self.told = 0
        self.hook("p33_soft_reset", self.reset)

    def guard(self):
        """Before a request that may restart the chip. No tick follows it.

        The wait before the restart and the end of the radio link are the
        work of other modules.
        """
        self.hook("os_time_dly", lambda ticks, *_: self.waits.append(("delay", ticks)))
        self.hook("bluetooth_disconnect", lambda *_: self.waits.append("disconnect"))

    def reset(self, *_):
        self.resets += 1

    def device(self, member, kind="B"):
        work, = self.read(controller("usb"), "I")
        return self.read(work + field("UsbWorkspace.device." + member), kind)[0]

    def enabled(self):
        """The interrupts that the pad has enabled, which the model would overwrite."""
        usb = self.usb
        return dict(tx_mask=usb.get(7, 0) | usb.get(8, 0) << 8,
                    rx_mask=usb.get(9, 0) | usb.get(10, 0) << 8)

    def packet(self, data=None, status=0):
        """One interrupt of endpoint zero. The bytes are those that the host sent."""
        if data is not None:
            self.store(self.regs[ADDRESS], data)
        self.usb[0, CSR] = (RX_READY if data is not None else 0) | status
        self.stage_irq(**self.enabled())
        self.interrupt(IRQ, budget=60000)
        return tuple(self.control_packets)

    def request(self, kind, command, value, index, length, data=None):
        reply = self.packet(pack("<BBHHH", kind, command, value, index, length))
        if data is not None and self.device("phase") == DATA_OUT:
            reply += self.packet(data)
        for _ in range(12):
            if self.device("phase") in (IDLE, ADDRESS_PENDING):
                break
            reply += self.packet()
        else:
            raise AssertionError("Unfinished control transfer")
        if self.device("phase") == ADDRESS_PENDING:
            # The pad has stalled an address that came with a data stage, and
            # takes its own address back at the next packet.
            reply += self.packet(b"")
        return self.seen(reply)

    def seen(self, reply=()):
        """The state of the pad, and what it wrote to the controller since the last step."""
        start, self.told = min(self.told, len(self.transfers)), len(self.transfers)
        writes = tuple((key, value) for key, read, value in self.transfers[start:] if not read)
        fields = tuple(self.load(controller(name), size) for name, size in STATE)
        return Step(reply, self.device("state"), self.device("phase"), self.resets, fields,
                    writes, dict(self.usb), tuple(self.waits), bool(self.device("receive", "I")),
                    self.regs[IO], self.regs[CONTROL])

    def bus(self, events):
        self.stage_irq(bus=events, tx=0, **self.enabled())
        self.interrupt(IRQ, budget=60000)
        return self.seen()

    def session(self, mode):
        self.begin(mode, configure=False)
        # The probe of the mode clears the hold, and the tool of the vendor the mark.
        self.write(controller("mode_hold"), "B", 1)
        self.write(controller("profile_dirty"), "B", 1)
        asked = STANDARD + HID + XINPUT
        setup = pack("<BBHHH", IN, GET_DESCRIPTOR, CONFIGURATION, 0, 255)
        # A reset of the bus without a host takes the address away.
        log = [self.bus(RESET)]
        log.append(self.request(OUT, SET_CONFIGURATION, 1, 0, 0))
        log += [self.request(*request) for request in asked]
        log.append(self.request(OUT, SET_ADDRESS, 200, 0, 0))
        log.append(self.request(OUT, SET_ADDRESS, 21, 0, 0))
        log.append(self.seen(self.packet()))
        log += [self.request(*request) for request in asked]
        # The host gives up a transfer, and the pad sees its own stall leave.
        for status in (SETUP_END, SENT_STALL, SETUP_END | SENT_STALL):
            self.packet(setup)
            log.append(self.seen(self.packet(status=status)))
            log.append(self.seen(self.packet()))
        # A new request arrives together with the end of the abandoned one.
        self.packet(setup)
        log.append(self.seen(self.packet(setup, status=SETUP_END)))
        log.append(self.seen(self.packet()))
        log.append(self.request(OUT, SET_DESCRIPTOR, DEVICE_DESCRIPTOR, 0, 8, bytes(8)))
        for value, index, length in ((2, 0, 0), (0x101, 0, 0), (1, 1, 0), (1, 0, 1), (1, 0, 0)):
            log.append(self.request(OUT, SET_CONFIGURATION, value, index, length))
        # From here on the pad sends its reports, and the model takes each.
        self.auto_ack = True
        log += [self.request(*request) for request in asked]
        log.append(self.request(OUT, SET_ADDRESS, 40, 0, 0))
        for value, data in REPORTS:
            log.append(self.request(CLASS | INTERFACE, SET_REPORT, value, 0, len(data), data))
        log += [self.frame() for _ in range(3)]
        for group in OUTPUT:
            for data in group:
                self.output(data)
                log.append(self.seen())
            log.append(self.frame())
            log.append(self.seen())
            log.append(self.frame())
            log.append(self.seen())
        log.append(self.request(OUT, SET_CONFIGURATION, 0, 0, 0))
        log.append(self.request(OUT, SET_ADDRESS, 33, 0, 0))
        log.append(self.request(OUT, SET_ADDRESS, 34, 1, 0))
        return log

    def first(self, mode, length, link, disconnect):
        """The length of the first request for the device tells the hosts apart."""
        self.begin(mode, configure=False)
        self.write(controller("link_pending"), "B", link)
        self.write(controller("disconnect_pending"), "B", disconnect)
        self.guard()
        log = [self.bus(RESET), self.request(IN, GET_DESCRIPTOR, DEVICE_DESCRIPTOR, 0, length)]
        if not self.resets:
            log.append(self.request(IN, GET_DESCRIPTOR, DEVICE_DESCRIPTOR, 0, 18))
            log.append(self.request(IN, GET_DESCRIPTOR, CONFIGURATION, 0, 255))
        return log

    def gone(self, mode, events, pending):
        """What the bus does to a configured pad. The chip restarts on some."""
        self.begin(mode)
        self.write(controller("disconnect_pending"), "B", pending)
        # The interfaces learn of a reset once the host has read them.
        log = [self.request(IN, GET_DESCRIPTOR, CONFIGURATION, 0, 255)]
        for event in events:
            log.append(self.bus(event))
            if self.resets:
                break
        return log


def test_usb_host(elf, app):
    def both(method, *arguments):
        original, rebuilt = (getattr(Host(image), method)(*arguments)
                             for image in ({"app": app}, {"elf": elf}))
        label = f"{method}{arguments}"
        require(len(rebuilt) == len(original), f"{label}: steps")
        for index, expected in enumerate(original):
            require(rebuilt[index] == expected, f"{label}, step {index}")
        return original

    replies, resets = set(), 0
    for mode in (10, 11, 12, 18):
        replies.update(b"".join(step.reply) for step in both("session", mode)
                       if isinstance(step, Step))
        for length in (8, 64):
            for link, disconnect in ((0, 0), (1, 0), (0, 1)):
                resets += both("first", mode, length, link, disconnect)[-1].resets
        for events in ((SUSPEND, RESUME), (RESET,), (SUSPEND | RESET,), (RESUME,)):
            for pending in (0, 1):
                resets += both("gone", mode, events, pending)[-1].resets
    require(len(replies) > 40, f"Different replies of the pad: {len(replies)}")
    require(resets > 20, f"Restarts of the chip: {resets}")
