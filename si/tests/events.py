"""Run the firmware event ring with preallocated storage for peripheral tests."""

from struct import pack

from addresses import at, default_image, field, size
from machine import require

DISPATCHER, CURRENT = at("events"), at("current_event")
QUEUE = 0x18E00
# The tagged image called the same BR23 ring EventQueue.
if default_image().is_reference:
    HEADER, READ, USED = size("EventQueue"), field("EventQueue.read"), field("EventQueue.used")
else:
    HEADER, READ, USED = size("cbuffer_t"), field("cbuffer_t.read_ptr"), field("cbuffer_t.data_len")
RING, RING_SIZE = QUEUE + HEADER, 256
EVENT_SIZE = size("SystemEvent")


def prepare_events(cpu):
    cpu.call("cbuf_init", QUEUE, RING, RING_SIZE)
    cpu.write(at("events", "queue"), "I", QUEUE)


def take_event(cpu):
    if not cpu.read(QUEUE + USED, "I")[0]:
        return None
    require(cpu.call("cbuf_read", QUEUE, CURRENT, EVENT_SIZE) == EVENT_SIZE, "Complete event")
    return cpu.read(CURRENT, "B3xIB3xI")


def voice_event(previous):
    # controller_voice_request assigns six bytes of a twenty-byte SystemEvent.
    data = bytearray(previous)
    data[0] = 16
    data[4:9] = pack("<IB", 0x43545200, 1)
    return bytes(data)
