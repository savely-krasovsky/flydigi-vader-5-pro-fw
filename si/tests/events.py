"""Run the firmware event ring with preallocated storage for peripheral tests."""

from struct import pack

from machine import require

DISPATCHER, CURRENT = 0x29E0, 0x6DEC
QUEUE = 0x18E00


def prepare_events(cpu):
    cpu.call(cpu.symbols.get("event_queue_init", 0x1E2A442), QUEUE, QUEUE+36)
    cpu.write(DISPATCHER+16, "I", QUEUE)


def take_event(cpu):
    if not cpu.read(QUEUE+24, "I")[0]:
        return None
    require(cpu.call(cpu.symbols.get("event_dequeue", 0x1E2A4C4), QUEUE) == 20, "Complete event")
    return cpu.read(CURRENT, "B3xIB3xI")


def voice_event(previous):
    # controller_voice_request assigns six bytes of a twenty-byte SystemEvent.
    data = bytearray(previous)
    data[0] = 16
    data[4:9] = pack("<IB", 0x43545200, 1)
    return bytes(data)
