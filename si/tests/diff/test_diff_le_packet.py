"""Peripheral LL control dispatch at the controller worker boundary."""

from binascii import crc_hqx
from collections import Counter
from struct import pack

from addresses import at, field, size
from machine import MEMCPY, require
from test_diff_le import EVENTS, LePort, le_radio
from test_diff_le_link import link_pair, new_link
from test_diff_le_procedure import PACKET, HANDLE
from test_diff_radio import Calibration

INFO = at("le_info")
RANDOM = 0x1E3B00
FEATURES = bytes.fromhex("2100000000000000")
VERSION = bytes.fromhex("094f001234")


class RadioRecords(LePort, Calibration):
    def __init__(self, **kwargs):
        super().__init__(seed=False, **kwargs)

    def sample_calibration(self, *_):
        # Offset and save flag sit on opposite sides of this call.
        self.write(PACKET + field("LeReceive.payload") + 1, "iB", -1, 1)
        return 0

    def record_adjustment(self, delta, *_):
        self.events.append(("adjust", delta))

    def change_event(self, data, offset, *_):
        instant, = self.read(data+offset, "H")
        self.write(PACKET + field("LeReceive.event_count"), "H", instant)
        return instant


def setup(elf, app):
    pair = link_pair(elf, app, RadioRecords)
    link = new_link(pair)
    pair.windows += ((link, size("LeLink")),)
    for cpu in pair.both:
        cpu.regs[RANDOM] = 0x123456AB
        cpu.write(at("hci_info", "event_mask[7]"), "B", 0x20)
        cpu.write(INFO, "B", 0x7f)
        cpu.store(at("le_info", "features"), FEATURES)
        cpu.write(at("le_info", "version"), "BxHH", 9, 79, 0x3412)
        cpu.write(link + field("LeLink.state"), "B", 7)
        cpu.write(link + field("LeLink.length.local_tx"), "HH", 127, 165)
        cpu.write(link + field("LeLink.length.local_tx_time"), "HH", 1128, 1432)
        cpu.write(le_radio("tx_limit"), "H", 251)
    return pair, link


def receive(pair, link, payload, llid=3, event=3):
    for cpu in pair.both:
        cpu.write(PACKET + field("LeReceive.header"), "HBxH", llid << 4, len(payload), event)
        cpu.store(PACKET + field("LeReceive.payload"), payload)
    pair.call("le_packet", link, PACKET, budget=30000)
    require(pair.factory.events == pair.rebuilt.events, f"Host output after {payload.hex()}")
    return pair.factory.events.copy()


def reply(pair, expected=None, sent=0):
    response = pair.call("le_queue_pop", le_radio("control"), result=True)
    if expected is None:
        require(not response, "Unexpected LL response")
        return
    require(response, f"Missing response {expected.hex()}")
    callback, header, length = pair.factory.read(response + field("LePacket.sent"), "IHB")
    require(callback == sent and (header >> 4 & 3) == 3, "LL response callback and framing")
    require(pair.factory.load(response + field("LePacket.payload"), length) == expected,
            f"Response to LL {expected.hex()}")
    pair.call("le_dma_release", response)


def meta(pair, expected):
    packet = pair.call("packet_pop", EVENTS, result=True)
    require(packet and pair.factory.load(packet, len(expected)+2) ==
            bytes((62, len(expected))) + expected, f"LE Meta {expected.hex()}")
    pair.call("packet_release", packet)


def test_le_packet(elf, app):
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
        peer = "peer_version" if op == 12 else "peer_features"
        require(pair.factory.load(at("le_info", peer), len(body)) == body,
                "Peer features or version")
    for op in (20, 21):
        receive(pair, link, pack("<B4H", op, 100, 1150, 165, 1200))
        reply(pair, pack("<B4H", 21, 165, 1432, 127, 1128) if op == 20 else None)
        meta(pair, pack("<B5H", 7, HANDLE, 100, 1128, 165, 1200))

    for enabled in (1, 0):
        request = bytes(range(22))
        for cpu in pair.both:
            cpu.write(INFO, "B", enabled << 4)
        receive(pair, link, b"\3"+request)
        reply(pair, b"\4"+b"\xab"*12, at("pause_data"))
        if enabled:
            meta(pair, pack("<BH", 5, HANDLE) + request[:10])
        else:
            reply(pair, b"\x0d\x06")
    pair.call("pause_data", link)
    require(pair.factory.read(le_radio("block_data"), "B") == (1,), "ACL pause on acknowledgement")
    for op, expected in ((6, b"\6"), (10, b"\x0b"), (11, None)):
        receive(pair, link, bytes([op]))
        reply(pair, expected)
        require(pair.factory.read(link + field("LeLink.encrypted"), "B") == (op != 11,),
                "Link encryption state")
    for encrypted in (0, 1):
        for cpu in pair.both:
            cpu.write(link + field("LeLink.encrypted"), "B", encrypted)
        for op in (18, 22, 23, 0x3f, 0x43, 0x4a, 255):
            events = receive(pair, link, bytes([op]))
            if encrypted and op not in (18, 22):
                require(events == [(4, bytes.fromhex("05040050003d"))],
                        "Unexpected encrypted opcode")
                reply(pair)
            else:
                reply(pair, bytes((7, op)))
    receive(pair, link, b"\2\x13")
    require(pair.factory.read(link + field("LeLink.state"), "B") == (8,), "Peer termination")
    return pair.results()


def test_calibration(elf, app):
    pair, link = setup(elf, app)
    receive(pair, link, b"\x45")
    reply(pair, bytes.fromhex("48060100"))
    data = pack("<i", -100)
    record = pack("<H", crc_hqx(data, 0)) + data
    for calibrated in (0, 1):
        for cpu in pair.both:
            cpu.write(at("radio_config", "oscillator_offset"), "hB", -100, calibrated)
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
        require(pair.factory.read(at("radio_config", "oscillator_offset"), "h") ==
                (-100 if calibrated else -66,), "Offset adjustment")
    for cpu in pair.both:
        cpu.write(at("radio_config", "oscillator_offset"), "hB", -100, 0)
        cpu.hook("radio_calibrated", cpu.sample_calibration)
        cpu.hook("radio_adjust_offset", cpu.record_adjustment)
    events = receive(pair, link, pack("<BIB", 0x49, 0x89ABCDEF, 0))
    require(events == [("write", 110, record), ("adjust", 0x89ABCDEF)], "Offset snapshot")
    reply(pair, b"\x50")
    return pair.results()


def test_updates(elf, app):
    counts, coverage = Counter(), set()
    for op in (0, 1):
        # Advancing the current event during the instant read must expire
        # the update, even though it was still valid on entry.
        pair, link = setup(elf, app)
        for cpu in pair.both:
            cpu.hook("bt_read16", cpu.change_event)
        packet = bytes([op]) + bytes(5 if op else 9) + pack("<H", 7)
        events = receive(pair, link, packet, event=4)
        require(events == [(4, bytes.fromhex("050400500028"))], "Event after instant read")
        counts += pair.counts
        coverage.update(pair.factory.coverage())

        for current, instant, previous in ((3, 3, 50), (4, 3, 10), (65534, 0, 100),
                                             (4, 7, 115), (4, 7, 20), (4, 7, 82),
                                             (4, 0x8002, 80), (4, 0x8003, 80)):
            pair, link = setup(elf, app)
            on_event = link + field("LeLink.on_event")
            after_event = link + field("LeLink.after_event")
            widening = link + field("LeLink.parameters.widening")
            channels = bytes.fromhex("0001080010")
            for cpu in pair.both:
                cpu.write(widening, "H", previous)
                if not op and previous == 115:
                    # Only the old interval is sampled before parsing.
                    cpu.write(widening, "H", 0)

                    def finish_parameters(data, offset, *_, machine=cpu):
                        if offset == 7:
                            machine.write(widening, "H", previous)
                        return machine.read(data+offset, "H")[0]

                    cpu.hook("bt_read16", finish_parameters)
            packet = (pack("<BB5H", 0, 2, 2, 50, 3, 150, instant) if not op else
                      pack("<B5sH", 1, channels, instant))
            events = receive(pair, link, packet, event=current)
            if 0 < (instant - current) % 65536 < 0x7fff:
                require(not events, "Early host event")
                if op:
                    require(pair.factory.load(link + field("LeLink.parameters.channels"), 5) ==
                            channels, "Pending channels")
                else:
                    require(pair.factory.read(link + field("LeLink.parameters.window"), "B") ==
                            (2,), "Window size")
                    require(pair.factory.read(widening, "HH") ==
                            (502, previous+82 if previous > 82 else 0), "Transition window")
                pair.call("le_link_event", link, (instant-1) % 65536, budget=20000)
                require(pair.factory.read(on_event, "I") == (on_event,), "Instant callback")
                if not op:
                    pending, = pair.factory.read(after_event, "I")
                    require(pair.factory.read(pending+8, "II") ==
                            (at("peripheral_update_complete"), instant),
                            "Deferred update completion")
                    pair.call("le_link_event", link, instant)
                    pair.call("le_process", at("le_layer", "worker"), budget=20000)
                    require(pair.factory.read(after_event, "II") == (after_event, after_event),
                            "Worker consumed the deferred action")
                    meta(pair, bytes.fromhex("03 00 5000 3200 0300 9600"))
            else:
                require(events == [(4, bytes.fromhex("050400500028"))], "Expired instant")
            counts += pair.counts
            coverage.update(pair.factory.coverage())
    return counts, coverage


def test_invalid(elf, app):
    class ControllerAssertion(Exception):
        pass

    def stop(*args):
        raise ControllerAssertion

    counts, coverage = Counter(), set()
    for op, role in ((3, 0), (3, 1), (4, 1), (5, 1), (13, 1), (14, 1), (15, 1), (16, 1)):
        pair, link = setup(elf, app)
        for cpu in pair.both:
            payload = bytes([op]) + (bytes(range(22)) if op == 3 else b"")
            cpu.write(link + field("LeLink.role"), "B", role)
            cpu.write(PACKET + field("LeReceive.header"), "HB", 0x30, len(payload))
            cpu.store(PACKET + field("LeReceive.payload"), payload)
            if op == 3 and role:
                def change_role(dst, src, length, arg, machine=cpu):
                    result = machine.copy(dst, src, length, arg)
                    if dst == link + field("LeLink.master_iv"):
                        machine.write(link + field("LeLink.role"), "B", 0)
                    return result

                cpu.hook(MEMCPY, change_role)
            cpu.hook("cpu_assert_debug", stop)
            try:
                cpu.call("le_packet", link, PACKET)
            except ControllerAssertion:
                continue
            raise AssertionError(f"Missing assertion on LL {op}")
        pair.check("LL assertion")
        if op == 3:
            copied = pair.factory.load(link + field("LeLink.master_diversifier"),
                                       8) + pair.factory.load(link + field("LeLink.master_iv"), 4)
            require(copied == (bytes(range(10, 22)) if role else bytes(12)),
                    "Peripheral role before and after request copies")
        pending, = pair.factory.read(le_radio("control"), "I")
        require((pending != le_radio("control")) == (op == 15), "Reply before assertion")
        counts += pair.counts
        coverage.update(pair.factory.coverage())
    return counts, coverage
