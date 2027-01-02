"""Hold the dialogue of a Switch console over the cable: the handshake, the
pairing, the subcommands, the colors of the vendor's tool and the sleep."""

from struct import pack

from arm_link import SWITCH, MainLink, images
from board import controller
from charge_cycle import wake
from machine import require
from test_arm_switch import cable_tick
from test_diff_endpoint import TX as TX_CSR
from test_diff_usb_irq import TX_DMA
from test_switch_console import (ACK, BANDS, COMMAND, DEVICE_INFO, ERASE_SPI, EXTENDED, FACTORY,
                                 HCI_STATE, HOME_LIGHT, IMU_ENABLE, MCU_CONFIG, MCU_NFC,
                                 MCU_SET_MODE, MCU_STATE, PAIRING, PLAYER_LIGHTS, READ_IMU,
                                 READ_SPI, REPLY, REPORT_MODE, RUMBLE_ENABLE, SHIPMENT, STANDARD,
                                 TRIGGER_TIME, USER, VIBRATION, WRITE_SPI, state)
from usb_start import SILENT, enumerate_switch, stage_output, start_reports, usb_irq

HANDSHAKE, HANDSHAKE_REPLY = 0x80, 0x81
# Requests of the handshake. Two of them are not of the console.
BAUD, TIMEOUT, UNKNOWN = 3, 5, 9
# Steps of the pairing.
ADDRESS, KEY, CONFIRM, RECONNECT = 1, 2, 3, 4
# The console, as the pad stores it, and one that the vendor's tool names: its
# address makes the pad answer the requests for the colors.
HOST = bytes.fromhex("98 b6 e9 12 34 56")
TOOL = bytes.fromhex("01 02 03 04 aa 55")
# A request of the vendor's tool for the colors at 6050 of the factory page.
COLORS = bytes.fromhex("55 aa")
SET_COLORS, GET_COLORS = 0xA0, 0xA1
# The colors that the tool sets, and the start of their record in the flash:
# its size and its number, and then the signature in front of the colors.
PALETTE = bytes(range(0x21, 0x2E))
RECORD = bytes((125, 0, 1, 0x35)) + PALETTE


class Registers(dict):
    """The registers of the USB controller. The host takes a report when the
    pad has asked this many times whether it may send the next one."""

    WAITS = 8

    def __init__(self, registers, take):
        super().__init__(registers)
        self.take = take
        self.waits = 0

    def get(self, key, default=None):
        if key == (1, TX_CSR) and self[key] & 1:
            self.waits += 1
            if self.waits == self.WAITS:
                self.take()
        return super().get(key, default)


class Cable:
    """The host of a pad that Main has put on the cable in the Switch mode."""

    def __init__(self, main, source):
        self.link = link = MainLink(main, source)
        self.control, self.reports, self.events, self.states = [], [], [], []
        self.counter = 0

        def attach():
            si = link.si
            wake(si, True, True, full=False)
            for _ in range(11):
                cable_tick(si)
                self.events.extend(si.next_frame())
            enumerate_switch(si, self.pulse)

        require(not link.start(SWITCH, True, cable=attach), "No pairing request")
        self.si = si = link.si
        si.usb = Registers(si.usb, self.take)
        start_reports(si, self.output, lambda: self.frame()[0])

    def pulse(self, **pending):
        si = self.link.si
        usb_irq(si, **pending)
        self.control.extend(si.control_packets)
        return b"".join(si.control_packets)

    def output(self, data):
        stage_output(self.si, data)
        self.pulse(tx=0, rx=4)

    def take(self):
        """The host takes the report that the pad has for it, if there is one."""
        si = self.si
        si.usb.waits = 0
        if si.usb[1, TX_CSR] & 1:
            self.reports.append(si.load(TX_DMA, 64))
            si.usb[1, TX_CSR] &= ~1

    def frame(self, ticks=1):
        """One sample of Main, and the reports that the pad sent in the ticks
        that the frame took."""
        si, link = self.si, self.link
        start = len(self.reports)
        cable_tick(si)
        link.elapse()
        link.controls.sample(0, (0, 0), None)
        link.poll()
        self.events.extend(si.next_frame(ticks))
        self.states.append(state(si))
        self.take()
        return self.reports[start:]

    def send(self, data, wait=2):
        """A report of the host, and what the pad sends in the frames after it."""
        self.output(data)
        return [report for _ in range(wait) for report in self.frame()]

    def command(self, command, *data, wait=2):
        self.counter = (self.counter + 1) & 15
        return self.send(bytes((COMMAND, self.counter)) + SILENT*2 + bytes((command, *data)), wait)

    def reply(self, command, *data):
        """The one reply to a subcommand."""
        replies = [r for r in self.command(command, *data) if r[0] == REPLY]
        require(len(replies) == 1 and replies[0][ACK+1] == command, f"Reply to {command:#x}")
        return replies[0]

    def read(self, address, length):
        reply = self.reply(READ_SPI, *pack("<IB", address, length))
        require(reply[ACK] == 0x90, f"Page at {address:#x}")
        return reply[ACK+7:ACK+7+length]

    def write(self, address, values):
        return self.command(WRITE_SPI, *pack("<IB", address, len(values)), *values)


def pairing(cable):
    """The console gives its address and takes the pad's, then the key."""
    local = cable.si.load(controller("local_address"), 6)
    reply = cable.reply(PAIRING, ADDRESS, *HOST)
    require(reply[ACK] == 0x81 and reply[ACK+3:ACK+9] == local, "Address of the pad")
    require(cable.reply(PAIRING, KEY)[ACK+2] == KEY, "Link key")
    require(cable.reply(PAIRING, CONFIRM)[ACK+2] == CONFIRM, "Pairing confirmed")
    # The pad knows the console that comes back, and starts again with another.
    require(cable.reply(PAIRING, RECONNECT, *HOST)[ACK+2] == CONFIRM, "Known console")
    require(cable.reply(PAIRING, RECONNECT, *HOST[:5], 0)[ACK+3:ACK+9] == local, "New console")
    cable.reply(PAIRING, 7)


def subcommands(cable):
    """The commands that set something on the cable, and the two pages."""
    require(cable.reply(DEVICE_INFO)[ACK] == 0x82, "Device information")
    cable.reply(SHIPMENT, 0)
    cable.reply(TRIGGER_TIME, *bytes(16))
    cable.reply(HOME_LIGHT, *bytes(25))
    for lights in (1, 0x0F, 0):
        cable.reply(PLAYER_LIGHTS, lights)
    for enabled in (0, 1, 2):
        cable.reply(IMU_ENABLE, enabled)
    cable.reply(RUMBLE_ENABLE, 1)
    cable.command(READ_IMU, 0, 1)
    for unknown in (0x00, 0x05, 0x07, 0x20, 0x2B, 0x41, 0x50, 0x52, 0xFF):
        cable.reply(unknown, 0)
    stick = bytes(range(0xB2, 0xB2+22))
    cable.write(USER+0x10, stick)
    require(cable.read(USER+0x10, 22) == stick, "User calibration written and read back")
    colors = bytes.fromhex("32 32 32 ff ff ff")
    cable.write(FACTORY+0x50, colors)
    require(cable.read(FACTORY+0x50, 6) == colors, "Body colors written and read back")
    cable.read(FACTORY+0xA8, 1)
    cable.read(USER+0x3F, 1)
    cable.write(FACTORY+0xBF, b"\x5a")
    for address in (FACTORY-1, FACTORY+0xA9, USER-1, USER+0x40):
        cable.command(READ_SPI, *pack("<IB", address, 4))
        cable.command(WRITE_SPI, *pack("<IB", address + (address == FACTORY+0xA9)*0x17, 2), 1, 2)
    cable.command(ERASE_SPI, *pack("<IB", USER, 16))
    # The modes of the report and of the MCU change nothing but the mode on
    # the cable, and a mode that is neither of the two is not taken.
    for mode in (EXTENDED, 0x3F, STANDARD):
        cable.reply(REPORT_MODE, mode)
        cable.reply(MCU_STATE, 1)
        cable.reply(MCU_CONFIG, MCU_SET_MODE, 0, MCU_NFC)
        cable.reply(MCU_STATE, 0)


def vibration(cable):
    """Each band on the left motor, on the right one and on both."""
    for index, band in enumerate(BANDS):
        for left, right in ((band, SILENT), (SILENT, band), (band, band)):
            cable.send(bytes((VIBRATION, index & 15)) + left + right)
    # A command carries the bands too, but only some commands take them.
    for command in (REPORT_MODE, RUMBLE_ENABLE, TRIGGER_TIME):
        cable.send(bytes((COMMAND, 0)) + BANDS[1]*2 + bytes((command, STANDARD)))
        for _ in range(24):
            cable.frame()


def tool(cable):
    """The vendor's tool reads and sets the colors once the pad is paired
    with its address."""
    request = COLORS + bytes((GET_COLORS, 0x60, 0x50))
    require(not any(r[:2] == COLORS for r in cable.send(request)), "Colors without the tool")
    cable.reply(PAIRING, ADDRESS, *TOOL)
    cable.reply(PAIRING, KEY)
    before = [r for r in cable.send(request) if r[:2] == COLORS]
    require(len(before) == 1 and before[0][2:5] == bytes((SET_COLORS, 0x60, 0x50)), "Colors")
    cable.send(COLORS + bytes((SET_COLORS, 0x60, 0x50)) + PALETTE)
    after = [r for r in cable.send(request) if r[:2] == COLORS]
    require(len(after) == 1 and after[0][5:18] == PALETTE, "Colors that the tool has set")
    require(cable.read(FACTORY+0x50, 13) == PALETTE, "The colors in the factory page")
    # What is not such a request goes on as a report of the console.
    for other in (COLORS + bytes((0xA2, 0x60, 0x50)), COLORS + bytes((GET_COLORS, 0x61, 0x50)),
                  COLORS + bytes((GET_COLORS, 0x60, 0x51)), b"\x55\xab" + request[2:],
                  b"\x54\xaa" + request[2:]):
        require(not any(r[:2] == COLORS for r in cable.send(other)), "Not a request for colors")


def handshake(cable):
    """The requests after the first ones, and the sleep of the console."""
    def answered(request):
        return [r[1] for r in cable.send(bytes((HANDSHAKE, request)), 3) if r[0] == HANDSHAKE_REPLY]

    require(answered(BAUD) == [BAUD] and not answered(UNKNOWN), "Baud rate")
    # A request for the baud rate after this one makes the pad leave the cable.
    require(not answered(TIMEOUT), "No answer to the timeout")
    cable.reply(HCI_STATE, 1)
    require(answered(BAUD) == [BAUD], "Baud rate before the pad leaves")
    for _ in range(40):
        cable.frame()


def asleep(cable):
    """A console that goes to sleep gets the reply and then the baud rate."""
    cable.counter += 1
    cable.output(bytes((COMMAND, cable.counter)) + SILENT*2 + bytes((HCI_STATE, 0)))
    # The pad waits a tick between the two, so this frame takes one more.
    reply, baud = cable.frame(ticks=2)
    require(reply[0] == REPLY and reply[ACK+1] == HCI_STATE and
            baud[:2] == bytes((HANDSHAKE_REPLY, BAUD)), "The reply and then the baud rate")
    for _ in range(40):
        cable.frame()


def saved(contents):
    """The flash without what differs by the compiler: the record of the
    colors ends in two bytes that the stack had, and its checksum covers them."""
    contents = bytearray(contents)
    start = contents.find(RECORD)
    require(start > 0 and contents.find(RECORD, start + 1) < 0, "One record of the colors")
    contents[start-1] = 0
    end = start + len(RECORD)
    contents[end:end+2] = bytes(2)
    return bytes(contents)


def run(main, source, last):
    cable = Cable(main, source)
    pairing(cable)
    subcommands(cable)
    vibration(cable)
    tool(cable)
    last(cable)
    si = cable.si
    return dict(requests=si.requests, replies=cable.link.bus.replies, control=cable.control,
                reports=cable.reports, events=cable.events, states=cable.states,
                nor=saved(si.contents()))


def test_switch_cable(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    for last in (handshake, asleep):
        original = run(main, factory, last)
        rebuilt = run(main, image, last)
        for key, expected in original.items():
            require(rebuilt[key] == expected, f"Switch cable {key} before {last.__name__}")
    kinds = [report[0] for report in original["reports"]]
    require(kinds.count(REPLY) > 60 and kinds.count(STANDARD) > 100, "Replies and input")
