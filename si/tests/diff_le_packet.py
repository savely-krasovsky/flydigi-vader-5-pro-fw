"""Peripheral LL control dispatch at the controller worker boundary."""

from binascii import crc_hqx
from collections import Counter
from struct import pack

from diff_le import LePort, LAYER, RADIOS
from diff_le_link import link_pair, new_link
from diff_le_procedure import PACKET, HANDLE
from diff_radio import Calibration, CONFIG
from machine import MEMCPY, require

INFO = 0x4E04
RANDOM = 0x1E3B00
FEATURES = bytes.fromhex("2100000000000000")
VERSION = bytes.fromhex("094f001234")


class RadioRecords(LePort, Calibration):
    def __init__(self, **kwargs):
        super().__init__(seed=False, **kwargs)

    def sample_calibration(self, *_):
        # Offset and save flag sit on opposite sides of this call.
        self.write(PACKET+26, "iB", -1, 1)
        return 0

    def record_adjustment(self, delta, *_):
        self.events.append(("adjust", delta))

    def change_event(self, data, offset, *_):
        instant, = self.read(data+offset, "H")
        self.write(PACKET+12, "H", instant)
        return instant


def setup(elf, app):
    pair = link_pair(elf, app, RadioRecords)
    link = new_link(pair)
    pair.windows += ((link, 304),)
    for cpu in pair.both:
        cpu.regs[RANDOM] = 0x123456AB
        cpu.write(0x4D5F, "B", 0x20)
        cpu.write(INFO, "B", 0x7f)
        cpu.store(INFO+34, FEATURES)
        cpu.write(INFO+50, "BxHH", 9, 79, 0x3412)
        cpu.write(link+52, "B", 7)
        cpu.write(link+276, "HH", 127, 165)
        cpu.write(link+288, "HH", 1128, 1432)
        cpu.write(RADIOS+490, "H", 251)
    return pair, link


def receive(pair, link, payload, llid=3, event=3):
    for cpu in pair.both:
        cpu.write(PACKET+8, "HBxH", llid << 4, len(payload), event)
        cpu.store(PACKET+25, payload)
    pair.call("le_packet", 0x1E1B55A, link, PACKET, budget=30000)
    require(pair.factory.events == pair.rebuilt.events, f"Host output after {payload.hex()}")
    return pair.factory.events.copy()


def reply(pair, expected=None, sent=0):
    response = pair.call("le_queue_pop", 0x1E0E5D6, RADIOS+400, result=True)
    if expected is None:
        require(not response, "Unexpected LL response")
        return
    require(response, f"Missing response {expected.hex()}")
    callback, header, length = pair.factory.read(response+8, "IHB")
    require(callback == sent and (header >> 4 & 3) == 3, "LL response callback and framing")
    require(pair.factory.load(response+16, length) == expected, f"Response to LL {expected.hex()}")
    pair.call("le_dma_release", 0x1E0E596, response)


def meta(pair, expected):
    packet = pair.call("packet_pop", 0x1E0E8DE, LAYER+44, result=True)
    require(packet and pair.factory.load(packet, len(expected)+2) ==
            bytes((62, len(expected))) + expected, f"LE Meta {expected.hex()}")
    pair.call("packet_release", 0x1E0E4FE, packet)


def compare(elf, app):
    pair, link = setup(elf, app)
    for llid in range(3):
        events = receive(pair, link, b"data", llid)
        expected = [(2, bytes((HANDLE, llid << 4, 4, 0)) + b"data")] if llid else []
        require(events == expected, "Data LLID dispatch")
    for op in (7, 17, 19, 24, 0x42):
        receive(pair, link, bytes([op, 0, 0]))
        reply(pair)
    for op in (8, 9, 12):
        body = bytes(range(1, 6 if op == 12 else 9))
        receive(pair, link, bytes([op])+body)
        reply(pair, {8: b"\x09"+FEATURES, 9: None, 12: b"\x0c"+VERSION}[op])
        start = 29 if op == 12 else 21
        require(pair.factory.load(INFO+start, len(body)) == body, "Peer features or version")
    for op in (20, 21):
        receive(pair, link, pack("<B4H", op, 100, 1150, 165, 1200))
        reply(pair, pack("<B4H", 21, 165, 1432, 127, 1128) if op == 20 else None)
        meta(pair, pack("<B5H", 7, HANDLE, 100, 1128, 165, 1200))

    for enabled in (1, 0):
        request = bytes(range(22))
        for cpu in pair.both:
            cpu.write(INFO, "B", enabled << 4)
        receive(pair, link, b"\3"+request)
        reply(pair, b"\4"+b"\xab"*12, 0x1E1B9B0)
        if enabled:
            meta(pair, pack("<BH", 5, HANDLE) + request[:10])
        else:
            reply(pair, b"\x0d\x06")
    pair.call("pause_data", 0x1E1B9B0, link)
    require(pair.factory.read(RADIOS+500, "B") == (1,), "ACL pause on acknowledgement")
    for op, expected in ((6, b"\6"), (10, b"\x0b"), (11, None)):
        receive(pair, link, bytes([op]))
        reply(pair, expected)
        require(pair.factory.read(link+59, "B") == (op != 11,), "Link encryption state")
    for encrypted in (0, 1):
        for cpu in pair.both:
            cpu.write(link+59, "B", encrypted)
        for op in (18, 22, 23, 0x3f, 0x43, 0x4a, 255):
            events = receive(pair, link, bytes([op]))
            if encrypted and op not in (18, 22):
                require(events == [(4, bytes.fromhex("05040050003d"))], "Unexpected encrypted opcode")
                reply(pair)
            else:
                reply(pair, bytes((7, op)))
    receive(pair, link, b"\2\x13")
    require(pair.factory.read(link+52, "B") == (8,), "Peer termination")
    return pair.results()


def compare_calibration(elf, app):
    pair, link = setup(elf, app)
    receive(pair, link, b"\x45")
    reply(pair, bytes.fromhex("48060100"))
    data = pack("<i", -100)
    record = pack("<H", crc_hqx(data, 0)) + data
    for calibrated in (0, 1):
        for cpu in pair.both:
            cpu.write(CONFIG+16, "hB", -100, calibrated)
        events = receive(pair, link, b"\x40")
        require(events == [(4, bytes.fromhex("fe020101"))], "Calibration status event")
        reply(pair, bytes((0x41, 255*calibrated, 255*calibrated, 6)))
        for save in (1, 0):
            events = receive(pair, link, pack("<BiB", 0x49, 17, save))
            if calibrated:
                require(not events, "Unexpected record write")
                reply(pair)
                continue
            require(events == ([("write", 110, record)] if save else []), "Saved offset order")
            reply(pair, b"\x50")
        require(pair.factory.read(CONFIG+16, "h") == (-100 if calibrated else -66,), "Offset adjustment")
    for cpu in pair.both:
        cpu.write(CONFIG+16, "hB", -100, 0)
        cpu.hook(cpu.symbols.get("radio_calibrated", 0x1E169FA), cpu.sample_calibration)
        cpu.hook(cpu.symbols.get("radio_adjust_offset", 0x1E16A40), cpu.record_adjustment)
    events = receive(pair, link, pack("<BIB", 0x49, 0x89ABCDEF, 0))
    require(events == [("write", 110, record), ("adjust", 0x89ABCDEF)], "Offset snapshot")
    reply(pair, b"\x50")
    return pair.results()


def compare_updates(elf, app):
    counts, coverage = Counter(), set()
    for op in (0, 1):
        # Advancing the current event during the instant read must expire
        # the update, even though it was still valid on entry.
        pair, link = setup(elf, app)
        for cpu in pair.both:
            cpu.hook(cpu.symbols.get("bt_read16", 0x1E0E5F4), cpu.change_event)
        packet = bytes([op]) + bytes(5 if op else 9) + pack("<H", 7)
        events = receive(pair, link, packet, event=4)
        require(events == [(4, bytes.fromhex("050400500028"))], "Event after instant read")
        counts += pair.counts
        coverage.update(pair.factory.coverage())

        for current, instant, previous in ((3, 3, 50), (4, 3, 10), (65534, 0, 100),
                                             (4, 7, 115), (4, 7, 20), (4, 7, 82),
                                             (4, 0x8002, 80), (4, 0x8003, 80)):
            pair, link = setup(elf, app)
            channels = bytes.fromhex("0001080010")
            for cpu in pair.both:
                cpu.write(link+40, "H", previous)
                if not op and previous == 115:
                    # Only the old interval is sampled before parsing.
                    cpu.write(link+40, "H", 0)

                    def finish_parameters(data, offset, *_, machine=cpu):
                        if offset == 7:
                            machine.write(link+40, "H", previous)
                        return machine.read(data+offset, "H")[0]

                    cpu.hook(cpu.symbols.get("bt_read16", 0x1E0E5F4), finish_parameters)
            packet = (pack("<BB5H", 0, 2, 2, 50, 3, 150, instant) if not op else
                      pack("<B5sH", 1, channels, instant))
            events = receive(pair, link, packet, event=current)
            if 0 < (instant - current) % 65536 < 0x7fff:
                require(not events, "Early host event")
                if op:
                    require(pair.factory.load(link+34, 5) == channels, "Pending channels")
                else:
                    require(pair.factory.read(link+25, "B") == (2,), "Window size")
                    require(pair.factory.read(link+40, "HH") ==
                            (502, previous+82 if previous > 82 else 0), "Transition window")
                pair.call("le_link_event", 0x1E1AB96, link, (instant-1) % 65536, budget=20000)
                require(pair.factory.read(link+228, "I") == (link+228,), "Instant callback")
                if not op:
                    pending, = pair.factory.read(link+236, "I")
                    require(pair.factory.read(pending+8, "II") == (0x1E1B9A8, instant),
                            "Deferred update completion")
                    pair.call("le_link_event", 0x1E1AB96, link, instant)
                    pair.call("le_process", 0x1E1B290, LAYER+8, budget=20000)
                    require(pair.factory.read(link+236, "II") == (link+236, link+236),
                            "Worker consumed the deferred action")
                    meta(pair, bytes.fromhex("03 00 5000 3200 0300 9600"))
            else:
                require(events == [(4, bytes.fromhex("050400500028"))], "Expired instant")
            counts += pair.counts
            coverage.update(pair.factory.coverage())
    return counts, coverage


def compare_invalid(elf, app):
    class ControllerAssertion(Exception):
        pass

    def stop(*args):
        raise ControllerAssertion

    counts, coverage = Counter(), set()
    for op, role in ((3, 0), (3, 1), (4, 1), (5, 1), (13, 1), (14, 1), (15, 1), (16, 1)):
        pair, link = setup(elf, app)
        for cpu in pair.both:
            payload = bytes([op]) + (bytes(range(22)) if op == 3 else b"")
            cpu.write(link+53, "B", role)
            cpu.write(PACKET+8, "HB", 0x30, len(payload))
            cpu.store(PACKET+25, payload)
            if op == 3 and role:
                def change_role(dst, src, size, arg, machine=cpu):
                    result = machine.copy(dst, src, size, arg)
                    if dst == link+164:
                        machine.write(link+53, "B", 0)
                    return result

                cpu.hook(MEMCPY, change_role)
            cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), stop)
            try:
                cpu.call(cpu.symbols.get("le_packet", 0x1E1B55A), link, PACKET)
            except ControllerAssertion:
                continue
            raise AssertionError(f"Missing assertion on LL {op}")
        pair.check("LL assertion")
        if op == 3:
            copied = pair.factory.load(link+148, 8) + pair.factory.load(link+164, 4)
            require(copied == (bytes(range(10, 22)) if role else bytes(12)),
                    "Peripheral role before and after request copies")
        pending, = pair.factory.read(RADIOS+400, "I")
        require((pending != RADIOS+400) == (op == 15), "Reply before assertion")
        counts += pair.counts
        coverage.update(pair.factory.coverage())
    return counts, coverage
