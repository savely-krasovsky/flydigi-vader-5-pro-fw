"""RAM shared by the CPU and the BR23 peripherals."""

from struct import Struct, unpack_from

from addresses import at, field, size
from kernel import seed_scheduler
from machine import Machine, require

EXCHANGE = at("acl_tx_pool")
LINK = 0x18000
CONTROL = LINK + field("RadioLink.control")
USER = LINK + field("RadioLink.user")
FRAME = 0x18200
TX = LINK + field("RadioLink.tx")
LE_PORT = 0x1C801C
SPI_DMA, LED_DMA, USB_DMA = 0x1E1D0C, 0x1E1E0C, 0x1E181C
FREE_LENGTH = field("FreePacket.length")
FREE_END = field("FreePacket.end_guard")
PACKET_END = field("Packet.end_guard")
PACKET_SIZE = size("Packet")
LIVE, RELEASED = b"\x5a"*4, b"\xa5"*4
POOL_HIGH = field("Packet.pool") + 2
# Soundbox has two private structs named hentry. The ACL allocator uses
# the guarded one. Only the two guards and the pool offset identify it.
LBUF_ENTRY = Struct("<I10xH4xI4x")


def transmit_bits(data, offset):
    """transmit_alloc clears the five LMP actions in a reused buffer.
    Check the other three bits against the old contents of that same byte."""
    block = offset - LBUF_ENTRY.size - field("TransmitPacket.actions")
    if (block >= size("lbuff_head") and not block % 4 and
            LBUF_ENTRY.unpack_from(data, block) == (0x12345678, block, 0x23456789)):
        return 0xe0
    return 0xff


def oscillator_caps(cpu):
    """The reference tag called the two capacitor settings Classic and LE power."""
    return cpu.image.address("rf", "classic_power" if cpu.factory else "cap_l")


def radio_value(cpu, address, value):
    """Only the Classic and LE exchange bounds and the PLL table are RAM addresses."""
    # The LE model records offsets from its port, the bus absolute addresses.
    if address in (0x1CFC44, 0x1CFC88, 0x1CFC84, 0x1CFCBC,
                   0x1CFC84 - LE_PORT, 0x1CFCBC - LE_PORT):
        return cpu.origin(value)
    return value


def register_value(cpu, address, value):
    """Compare DMA addresses by the buffer and the offset in it."""
    if value is None:
        return value
    if address in (SPI_DMA, LED_DMA) or USB_DMA <= address < USB_DMA+36:
        return cpu.origin(value)
    return radio_value(cpu, address, value)


def registers(cpu):
    return {a: register_value(cpu, a, v) for a, v in cpu.regs.items()}


def free_header(data, block, end):
    """The two forms of free storage left by packet_release and packet_alloc."""
    length, = unpack_from("<H", data, block + FREE_LENGTH)
    if not PACKET_SIZE <= length <= end - block or length % 4:
        return False
    first = data[block:block+4]
    tail = block + FREE_END
    if data[tail:tail+4] == LIVE:
        return first in (LIVE, RELEASED)
    # After coalescing, a longer payload can overwrite the first guard.
    # The length of a DMA packet is followed by zero claim/reference bytes.
    # Two equal queue pointers before a released block also share a low half.
    tail = block + PACKET_END
    original, = unpack_from("<I", data, block + field("Packet.length"))
    return data[tail:tail+4] == RELEASED and (first == RELEASED or original == length)


def moved_pool_headers(cpu, data):
    """FreePacket.length replaces just the low half of Packet.pool."""
    expected = bytearray(data)
    for name in ("receive_pool", "transmit_pool"):
        pool = at("le_controller", "exchange." + name)
        old, new = pool >> 16, cpu.at(pool) >> 16
        if old == new:
            continue
        start = pool - at("le_controller")
        end = start + size("LeExchange." + name)
        cursor = start + size("PacketPool") + POOL_HIGH
        high = old.to_bytes(2, "little")
        while (pos := data.find(high, cursor, end)) >= 0:
            cursor = pos + 1
            block = pos - POOL_HIGH
            if block % 4 == 0 and free_header(data, block, end):
                expected[pos:pos+2] = new.to_bytes(2, "little")
    return bytes(expected)


class Radio(Machine):
    def __init__(self, **options):
        super().__init__(**options)
        seed_scheduler(self)
        self.write(LINK + field("RadioLink.frame"), "I", FRAME)
        for head in (CONTROL, USER):
            self.write(head, "II", head, head)
        self.reads = 0

    def mmio(self, address, width, write, value):
        require(address == 0x1CFC44 and not write and width == 4, "Radio exchange memory")
        self.reads += 1
        return self.at(EXCHANGE)
