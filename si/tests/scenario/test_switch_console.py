"""Hold the dialogue of a Switch console over Classic HID: the subcommands, the
two flash pages that the pad keeps in RAM and the NFC reader of its MCU."""

from hashlib import blake2b
from struct import pack

from addresses import at
from arm_link import SWITCH, images
from board import controller
from machine import require
from test_arm_classic import ACL, Classic, channel
from usb_start import SILENT

INTERRUPT = 0x51
# Report IDs of the console and of the pad.
COMMAND, VIBRATION, MCU_REQUEST = 0x01, 0x10, 0x11
REPLY, STANDARD, EXTENDED = 0x21, 0x30, 0x31
# Subcommands.
PAIRING, DEVICE_INFO, REPORT_MODE, TRIGGER_TIME, HCI_STATE, SHIPMENT = 1, 2, 3, 4, 6, 8
READ_SPI, WRITE_SPI, ERASE_SPI, MCU_CONFIG, MCU_STATE = 0x10, 0x11, 0x12, 0x21, 0x22
PLAYER_LIGHTS, HOME_LIGHT, IMU_ENABLE, READ_IMU, RUMBLE_ENABLE = 0x30, 0x38, 0x40, 0x43, 0x48
# Where the reply to a subcommand has its acknowledgement, counted from the
# report ID. The command and its data follow.
ACK = 13
# The pages. Reads of the factory page end at 60a8 and writes at 60bf.
FACTORY, USER = 0x6000, 0x8000
# McuRequest.operation and the commands of the NFC reader.
STATUS, NFC = 1, 2
INITIALIZE, POLL, IDLE, FINISH_WRITE, READ, WRITE = 0, 1, 2, 4, 6, 8
MCU_SET_MODE, MCU_NFC, MCU_STANDBY = 0x21, 4, 1
# What the pad remembers of a console, by the names and sizes its parts have
# in the factory image, and the flags and the motors that the dialogue changes.
STATE = (("subcommand", 1), ("switch_mode", 1), ("switch_usb", 1), ("report_mode", 1),
         ("hid_length", 1), ("switch_startup", 1), ("reply_pending", 1), ("suspend_reply", 1),
         ("imu_enabled", 1), ("mcu_mode", 1), ("mcu", 312), ("mcu_length", 1),
         ("mcu_mailbox", 100), ("nfc", 12), ("tag", 540), ("switch_user", 64),
         ("switch_factory", 192), ("colors", 13), ("switch_rumble", 10), ("rumble_level", 1),
         ("spi_address", 2), ("spi_length", 1), ("flags", 4), ("report_flags", 4), ("motors", 2),
         ("acl_sent", 4), ("acl_timeout", 4))
# High and low bands of a vibration, each with the frequency and the amplitude.
# Most run the motor, some are the silence of a console, and some change what
# the pad remembers of the last low amplitude.
BANDS = tuple(bytes.fromhex(band) for band in (
    "00 01 40 40", "80 40 41 40", "04 b4 01 4e", "80 8c 41 40", "80 38 41 40", "7c 18 41 40",
    "78 18 41 40", "c2 03 0f 40", "c2 00 0f 40", "1a 18 40 40", "03 18 40 40", "f0 20 40 40",
    "78 58 40 40", "0c 58 40 40", "00 01 33 72", "00 01 40 72", "00 01 40 52", "00 01 5a 57",
    "00 01 1b 5b", "00 01 17 5a", "00 01 4b 57", "00 01 36 43", "00 01 31 4b", "00 01 31 4a",
    "00 01 3c 46", "00 01 80 46", "00 01 c0 60", "00 01 00 46", "00 01 20 41", "00 01 20 72",
    "00 01 20 73", "00 c9 20 50", "01 c8 20 50", "20 01 20 50", "00 01 40 4f", "20 c8 00 40",
    "00 01 40 60", "00 01 40 61"))
# The last low amplitude of each transport, which a later report can double.
LEVELS = ("wireless_level", "usb_level")


def state(si):
    """A digest of all that the pad remembers of the console."""
    parts = [si.load(controller(name), length) for name, length in STATE]
    return blake2b(b"".join(parts + [si.load(at(name), 1) for name in LEVELS]),
                   digest_size=8).digest()


class Console(Classic):
    """The peer of test_arm_classic, which here asks instead of only listening."""

    def __init__(self, *args):
        self.counter = 0
        self.inputs = []
        self.states = []
        super().__init__(*args)

    def tick(self, keys=0):
        result = super().tick(keys)
        self.states.append(state(self.link.si))
        return result

    def check_input(self, packet):
        # The replies and the extended reports are compared between the images.
        self.inputs.append(packet[5:])

    def output(self, report, body=b"", wait=3, bands=SILENT*2):
        """Send a report and give the pad time to answer. The answers since
        the report went out are returned."""
        self.counter = (self.counter + 1) & 15
        start = len(self.inputs)
        data = bytes((0xA2, report, self.counter)) + bands + body
        self.exchange(channel(0x41, data), llid=ACL)
        for _ in range(wait):
            self.exchange()
        return self.inputs[start:]

    def command(self, command, *data, wait=3):
        return self.output(COMMAND, bytes((command, *data)), wait)

    def reply(self, command, *data):
        """The one reply to a subcommand."""
        replies = [r for r in self.command(command, *data) if r[0] == REPLY]
        require(len(replies) == 1 and replies[0][ACK+1] == command, f"Reply to {command:#x}")
        return replies[0]

    def read(self, address, length):
        reply = self.reply(READ_SPI, *pack("<IB", address, length))
        require(reply[ACK] == 0x90 and reply[ACK+2:ACK+7] == pack("<IB", address & 0xFFFF, length),
                f"Page header of {address:#x}")
        return reply[ACK+7:ACK+7+length]

    def write(self, address, values):
        return self.command(WRITE_SPI, *pack("<IB", address, len(values)), *values)

    def mcu(self, operation, command=0, block=0, payload=b"", wait=3):
        body = bytes((operation, command, block, 0, 0, len(payload))) + payload
        return [r for r in self.output(MCU_REQUEST, body, wait) if r[0] == EXTENDED]


def handshake(console):
    """What a console asks when the pad connects."""
    info = console.reply(DEVICE_INFO)
    require(info[ACK] == 0x82, "Device information")
    console.reply(SHIPMENT, 0)
    for address, length in ((FACTORY, 16), (FACTORY+0x50, 13), (FACTORY+0x80, 24),
                            (FACTORY+0x98, 16), (FACTORY+0x3D, 25), (USER+0x10, 24),
                            (USER+0x26, 26)):
        console.read(address, length)
    console.reply(TRIGGER_TIME, *bytes(16))
    console.reply(IMU_ENABLE, 1)
    console.reply(RUMBLE_ENABLE, 1)
    console.reply(PLAYER_LIGHTS, 1)
    console.reply(HOME_LIGHT, *bytes(25))


def pages(console):
    """Both pages keep what the console writes, and nothing lies outside them."""
    stick = bytes(range(0xB2, 0xB2+22))
    console.write(USER+0x10, stick)
    require(console.read(USER+0x10, 22) == stick, "User calibration written and read back")
    colors = bytes.fromhex("32 32 32 ff ff ff")
    console.write(FACTORY+0x50, colors)
    require(console.read(FACTORY+0x50, 6) == colors, "Body colors written and read back")
    # The last byte that can be read, and the range that can only be written.
    console.read(FACTORY+0xA8, 1)
    console.write(FACTORY+0xB0, b"\x5a"*4)
    for address in (FACTORY-1, FACTORY+0xA9, USER-1, 0x2000):
        replies = console.command(READ_SPI, *pack("<IB", address, 4))
        require(all(r[ACK+2:ACK+4] != pack("<H", address) for r in replies if r[0] == REPLY),
                f"No page at {address:#x}")
    console.command(WRITE_SPI, *pack("<IB", FACTORY+0xC0, 2), 1, 2)
    console.command(ERASE_SPI, *pack("<IB", USER, 16))


def modes(console):
    """The report that carries the input changes with the mode, and the MCU
    answers in the extended one."""
    console.command(PAIRING, 4, *bytes(6))
    console.command(READ_IMU, 0, 1)
    for unknown in (0x00, 0x05, 0x07, 0x20, 0x2B, 0x41, 0x50, 0x52, 0xFF):
        console.command(unknown, 0)
    console.command(REPORT_MODE, STANDARD)
    console.command(MCU_STATE, 1)
    console.command(MCU_CONFIG, MCU_SET_MODE, 0, MCU_STANDBY)
    console.mcu(STATUS)
    console.command(REPORT_MODE, EXTENDED)
    console.command(MCU_STATE, 1)
    console.mcu(STATUS)
    console.command(MCU_STATE, 0)
    console.mcu(STATUS)
    console.command(MCU_STATE, 1)


def vibration(console):
    """Each band on the left motor, on the right one and on both."""
    for band in BANDS:
        for left, right in ((band, SILENT), (SILENT, band), (band, band)):
            console.output(VIBRATION, wait=1, bands=left + right)
    console.output(VIBRATION, wait=24)


def reader(console):
    """The NFC reader: it finds a tag, hands out all of it or one page, and
    takes a new one in sections."""
    console.command(MCU_CONFIG, MCU_SET_MODE, 0, MCU_NFC)
    console.mcu(STATUS)
    # The reader takes some requests to start, whatever they are.
    for _ in range(9):
        console.mcu(NFC, FINISH_WRITE)
    for _ in range(8):
        console.mcu(NFC, INITIALIZE)
        console.mcu(NFC, POLL)
        console.mcu(NFC, INITIALIZE)
    console.mcu(NFC, IDLE)
    console.mcu(NFC, POLL, payload=bytes.fromhex("01 00 00 2c 01"))
    # A read goes on with each request that leaves the command alone: two
    # reports of a tag found, the tag in two parts, then the end. A block
    # number above zero asks for one page.
    for block in (0, 1, 5):
        console.mcu(NFC, READ, payload=bytes((0, 0, block)))
        for _ in range(6):
            console.mcu(NFC, FINISH_WRITE)
    # A write starts with page 4 of the tag, a page number and a size, and
    # goes on in further packets. Where a section ends the next page and size
    # follow, and here the rest of the packet belongs to the new section.
    header = bytes(17) + b"\xa5\x00\x00\x00"
    console.mcu(NFC, WRITE, 1, header + bytes((3, 4, 60)) + bytes(range(1, 11)))
    console.mcu(NFC, WRITE, 2, bytes(range(0x40, 0x72)) + bytes((9, 5)) + bytes(range(0x21, 0x29)))
    # This packet ends with the page and the size of the next section.
    console.mcu(NFC, WRITE, 1, header + bytes((3, 6, 20)) + bytes(range(0x51, 0x5B)))
    console.mcu(NFC, WRITE, 2, bytes(range(0x61, 0x6B)) + bytes((12, 4)))
    # A section that ends inside the first packet takes its page and its
    # size from the two bytes before its end.
    console.mcu(NFC, WRITE, 1, header + bytes((3, 7, 4)) + bytes((0x71, 0x72, 9, 3, 0x75, 0x76)))
    # A block without a number goes on with the section, as any but the first.
    console.mcu(NFC, WRITE, 0, bytes(range(0x81, 0x85)))
    # Anything but the start of a write is ignored in the first block.
    console.mcu(NFC, WRITE, 1, header + bytes((2, 4, 8)))
    console.mcu(NFC, FINISH_WRITE)
    for _ in range(8):
        console.mcu(NFC, POLL)
    for block in (0, 5, 6, 10):
        console.mcu(NFC, READ, payload=bytes((0, 0, block)))
        for _ in range(6):
            console.mcu(NFC, FINISH_WRITE)
    console.mcu(NFC, 9)
    console.mcu(3)
    console.command(MCU_CONFIG, MCU_SET_MODE, 0, MCU_STANDBY)
    console.mcu(STATUS)
    console.command(REPORT_MODE, STANDARD)


def run(main, source):
    console = Console(main, source, SWITCH, None)
    console.connect(False)
    console.hid()
    # A console that does not set the lights is taken for one after a while.
    for _ in range(110):
        console.exchange()
    handshake(console)
    pages(console)
    vibration(console)
    modes(console)
    reader(console)
    # The console puts the pad to sleep, which drops the link.
    console.command(HCI_STATE, 0, wait=40)
    si = console.si
    return dict(requests=si.requests, replies=console.link.bus.replies, events=console.events,
                radio=console.transfers, inputs=console.inputs, states=console.states,
                nor=si.contents())


def test_switch_console(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    original = run(main, factory)
    rebuilt = run(main, image)
    for key, expected in original.items():
        require(rebuilt[key] == expected, f"Switch console {key}")
    kinds = [report[0] for report in original["inputs"]]
    require(kinds.count(REPLY) > 30 and kinds.count(EXTENDED) > 50, "Replies and MCU reports")
