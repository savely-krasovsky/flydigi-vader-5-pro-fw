"""Run the firmware event ring with preallocated storage for peripheral tests."""

from struct import pack

from addresses import at, field, size
from machine import require

DISPATCHER, CURRENT = at("events"), at("current_event")
QUEUE = 0x18E00
# The bytes of the queued events, which follow the queue in RAM.
RING, RING_SIZE = QUEUE + size("EventQueue"), 256


def prepare_events(cpu):
    cpu.call(cpu.symbols["event_queue_init"], QUEUE, RING)
    cpu.write(at("events", "queue"), "I", QUEUE)


def take_event(cpu):
    if not cpu.read(QUEUE + field("EventQueue.used"), "I")[0]:
        return None
    require(cpu.call(cpu.symbols["event_dequeue"], QUEUE) == 20, "Complete event")
    return cpu.read(CURRENT, "B3xIB3xI")


def voice_event(previous):
    # controller_voice_request assigns six bytes of a twenty-byte SystemEvent.
    data = bytearray(previous)
    data[0] = 16
    data[4:9] = pack("<IB", 0x43545200, 1)
    return bytes(data)
