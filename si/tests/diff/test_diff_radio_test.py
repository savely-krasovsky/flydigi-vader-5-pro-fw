"""Classic packet geometry and factory test modes using simulated RF ports."""

from itertools import product

from addresses import at, field, size
from baseband import LINK, USER, radio_value
from machine import require
from test_diff_classic_clock import STATE
from test_diff_classic_sleep import MASK
from test_diff_exchange import BASE, EXCHANGE, FLAGS, FRAMES
from test_diff_radio import CONFIG
from test_diff_radio_pll import RadioPair, RadioPort, TRIM

TEST, INPUT = LINK+320, LINK+384
# A packet somewhere inside the pool. The tests do not use its allocator.
TX = at("acl_tx_pool")+36
PATTERN = 0x1C00D0


class RadioTestPort(RadioPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update({PATTERN: 0xff, BASE: self.at(EXCHANGE), MASK: 0xffffffff})

    def mmio(self, address, width, write, value):
        if address not in (BASE, MASK, PATTERN):
            return super().mmio(address, width, write, value)
        require(width == 4 and not (write and address == BASE), "Classic test port")
        if write:
            self.regs[address] = value
        else:
            value = self.regs[address]
        self.accesses.append((address, write, radio_value(self, address, value)))
        return value


def setup(elf, app):
    windows = ((CONFIG, size("RadioConfig")), (STATE, size("Baseband")),
               (FLAGS, size("schedule_flags")),
               (TRIM, size("radio_trim")), (LINK, 512), (TX, 1056),
               (EXCHANGE, size("ClassicExchange")))
    pair = RadioPair(elf, app, windows, RadioTestPort)
    for cpu in pair.both:
        cpu.write(LINK + field("RadioLink.frame"), "I", FRAMES)
        cpu.write(LINK + field("RadioLink.tx[0]"), "I", TX)
        cpu.write(LINK + field("RadioLink.test"), "I", TEST)
        cpu.write(CONFIG, "H", 9)
        cpu.store(at("radio_config", "bank_limit"), bytes(range(0, 248, 8))+b"\x16")
    return pair


def test_radio_test(elf, app):
    pair = setup(elf, app)
    # Type zero has no payload entry. Each group falls back to its last
    # entry, and unknown groups use the basic voice table.
    fallback = {0: (339, 15), 2: (1021, 15), 3: (540, 13)}
    tables = {}
    for group, symbol, count in (
            (0, "basic_limits", 10),
            (1, "basic_voice_limits", 3),
            (2, "enhanced_limits", 6),
            (3, "enhanced_voice_limits", 4)):
        table = at(symbol)
        limits = [cpu.load(table, count*4) for cpu in pair.both]
        require(limits[0] == limits[1], f"Packet limits for group {group}")
        entries = {}
        for index in range(count):
            offset = 4*index
            packet_type, = pair.factory.read(table+offset+2, "H")
            entries[packet_type] = pair.address(table+offset)
        tables[group] = entries, next(reversed(entries.values()))
    for group, kind in product((0, 1, 2, 3, 4, 15, 255), range(16)):
        entries, last = tables.get(group, tables[1])
        limit = pair.call("radio_packet_limit", kind, group, result=entries.get(kind, last))
        if kind == 0:
            require(pair.factory.read(limit, "HH") == fallback.get(group, (180, 13)),
                    "DUT packet fallback")
    for offset in range(79):
        channel = pair.call("radio_test_channel", offset, result=True)
        require(channel == offset//2 + 40*(offset % 2), "Synthesizer channel")
    for scenario, hopping, mode, kind in product((*range(11), 255), (0, 1), (0, 64),
                                                 (3, 31, 32, 47)):
        for cpu in pair.both:
            cpu.store(TEST, b"\x55"*size("TestMode"))
            cpu.write(TEST, "4B", scenario, hopping, 37, 70)
            cpu.write(TEST + field("TestMode.packet_type"), "B", kind)
            cpu.write(FRAMES + field("RadioFrame.mode"), "BB", mode, 1)
        pair.call("radio_test_configure", LINK)
        expected_format = 1 | (64 if hopping and mode >= 64 else 0)
        require(pair.factory.read(FRAMES + field("RadioFrame.mode"), "BB") ==
                (mode | (8 if kind > 31 else 0),
                                                       expected_format), "DUT format and EDR")
        if not hopping:
            require(pair.factory.read(FRAMES + field("RadioFrame.tx_frequency"), "BxB") == (58, 35),
                    "Fixed TX and RX channels")
    # The factory test mode queues payloads using the embedded TX link.
    first = TX + field("TransmitPacket.queue")
    second = first + 32
    for cpu in pair.both:
        cpu.write(USER, "II", USER, USER)
    for entry in (first, second):
        pair.call("radio_test_enqueue", entry, USER)
    require(pair.factory.read(USER, "II") == (first, second) and
            pair.factory.read(first, "II") == (second, USER) and
            pair.factory.read(second, "II") == (USER, first), "Test transmit queue order")
    return pair.results()


def test_fcc(elf, app):
    pair = setup(elf, app)
    pair.call("radio_fcc_parameters", INPUT)
    for cpu in pair.both:
        cpu.write(at("baseband", "test_link"), "I", LINK)
    for frequency in range(79):
        channel = pair.call("radio_frequency_index", frequency, result=True)
        require(channel == frequency//2 + 40*(frequency & 1), "FCC synthesizer channel")
    lengths = (27, 183, 339, 54, 367, 679, 83, 552, 1021)
    for index, direction, pattern, hopping in product(range(9), (0, 1), (0, 1), (0, 1)):
        for cpu in pair.both:
            cpu.store(TX, bytes(1056))
            cpu.write(INPUT, "6B", direction, index*9, index, pattern, (index-1) & 255, hopping)
        pair.call("radio_fcc_parameters", INPUT, budget=100000)
        length = lengths[index]
        require(pair.factory.read(TX + field("TransmitPacket.length"), "H") == (length,),
                "FCC packet length")
        require(pair.factory.load(TX + field("TransmitPacket.data"), length) ==
                bytes([255*pattern])*length, "Test payload")
    # Overlay input and work area. The command snapshots all six bytes before it
    # writes the TX/RX channel pair over the input packet index and pattern.
    for frequency in range(79):
        for cpu in pair.both:
            cpu.write(TEST, "6B", 1, frequency, 2, 0, 0xff, 0)
        pair.call("radio_fcc_parameters", TEST, budget=100000)
        channel = frequency//2 + 40*(frequency & 1)
        require(pair.factory.read(FRAMES + field("RadioFrame.tx_frequency"), "BxB") ==
                (channel, channel), "Fixed FCC channel")
        require(pair.factory.read(TEST + field("TestMode.direction"), "BBb") == (1, 0, -1),
                "FCC parameter snapshot")
        require(pair.factory.read(TX + field("TransmitPacket.length"), "H") == (lengths[2],),
                "FCC packet index")
    return pair.results()
