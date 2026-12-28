"""Synchronous connection allocation, negotiation and controller notifications."""

from itertools import product
from struct import pack

from diff_discovery import DATA, DESCRIPTOR, INFO, PEER, event
from diff_lmp_legacy import process
from diff_lmp_release import DecoderPort, connected
from diff_lmp_role import advance
from diff_radio_link import open_link
from diff_sniff import FIRST, SECOND, pop
from events import CURRENT, QUEUE, prepare_events, take_event, voice_event
from machine import require

HANDLE = 0x4EC4


def compare(elf, app):
    pair, link = connected(elf, app, DecoderPort)
    pair.windows += ((HANDLE, 1),)
    for cpu in pair.both:
        cpu.write(link+196, "I", 0x241804)
    for kind in range(3):
        pair.call("lmp_connection_request", 0x1E1DC18, link, kind)
        require(event(pair) == b"\x04\x0a"+PEER+bytes([4, 24, 36, kind]), "Incoming link")
    for i in range(13):
        voice = pair.call("lmp_esco_open", 0x1E1CDA8, FIRST, result=True)
        require(pair.factory.read(voice, "B") == ((i+1) % 11+1,), "Synchronous handle")
        require(pair.factory.read(voice+24, "I") == (FIRST,), "Synchronous owner")
        require(pair.factory.load(voice+1, 23) == bytes(23), "Clean synchronous record")
        for cpu in pair.both:
            cpu.write(voice+2, "B", 2)
            cpu.write(FIRST+77, "B", 1)
        reason = 0x16 if i == 11 else 0
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, reason)
        require(pair.factory.read(FIRST+124, "I") == (0,), "Clear synchronous owner")
        require(pair.factory.read(FIRST+40, "B") == (10,), "Return to connected stage")
        require(pair.factory.read(FIRST+77, "B") == (0,), "Clear synchronous state")
        if reason:
            expected = bytes((5, 11, 0, (i+1) % 11+1, 0, reason, 2)) + PEER
            require(event(pair) == expected, "Disconnect the assigned synchronous handle")
            pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, reason)
        require(not event(pair), "No duplicate or silent disconnect report")
    # Supply identical nonzero stack contents for a raw cross-CPU comparison.
    # The full negotiation below also checks frames left by different callers.
    for cpu in pair.both:
        prepare_events(cpu)
    for start in (0x21, 0xc0):
        previous = bytes(range(start, start+20))
        for cpu in pair.both:
            cpu.store(cpu.call_stack-24, previous)
        pair.call("controller_voice_request", 0x1E17F4A)
        for cpu in pair.both:
            require(take_event(cpu) is not None, "Controller requested a synchronous link")
            require(cpu.load(CURRENT, 20) == voice_event(previous), "Full voice notification")
        pair.check("Voice notification stack residue")
    return pair.results()


class VoicePort(DecoderPort):
    """Keep the unused bytes tied to the stack that supplied them."""

    # Cover the whole 256-byte ring, including transfers across its end.
    begin = QUEUE + 36
    end = begin + 256
    ordered_windows = (*DecoderPort.ordered_windows[:-1], (DATA, end - DATA))
    request_entry = None
    pending_event = None

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.request_entry = self.symbols.get("controller_voice_request", 0x1E17F4A)
        self.cpu.add_breakpoint(self.request_entry)
        self.notifications = []
        self.submitted = []

    def run(self, count):
        ran = super().run(count)
        if self.cpu.pc == self.request_entry:
            require(self.pending_event is None, "Previous voice notification was not copied")
            # One saved return address precedes the local event.
            source = self.cpu.get_reg("sp") - 24
            data = voice_event(self.load(source, 20))
            self.pending_event = source, data
            self.notifications.append(data)
            self.submitted.append(data)
            if ran < count:
                ran += super().run(count - ran)
        return ran

    def call(self, *args, **kwargs):
        result = super().call(*args, **kwargs)
        require(self.pending_event is None, "Incomplete voice notification")
        return result

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if size == 0:
            return result
        if self.begin <= dst < self.end:
            require(self.pending_event is not None, "Unexpected voice notification")
            source, pending = self.pending_event
            expected = pending[:size]
            require(src == source and len(expected) == size, "Voice event source and size")
            self.pending_event = (source+size, pending[size:]) if size < len(pending) else None
            ring, tag, offset = dst, "memcpy destination", self.call_stack - src
        elif self.begin <= src < self.end:
            require(self.notifications, "Voice event underflow")
            pending = self.notifications[0]
            expected = pending[:size]
            require(dst == CURRENT+20-len(pending) and len(expected) == size, "Voice dequeue")
            if size < len(pending):
                self.notifications[0] = pending[size:]
            else:
                self.notifications.pop(0)
            ring, tag, offset = src, "memcpy source", dst - CURRENT
        else:
            return result
        # Check every byte, including the caller's previous stack contents.
        # Compare the position of each validated transfer between CPUs.
        require(self.load(dst, size) == expected, "Voice event and untouched stack")
        if self.ram_order is not None:
            events = self.ram_order.events
            require(events[-1] == (tag, ring, size, expected), "Voice event ring transfer")
            events[-1] = (tag + " (voice)", ring, size, offset)
        return result


def compare_parameters(elf, app):
    pair, link = connected(elf, app, VoicePort)
    pair.windows += ((HANDLE, 1),)
    for cpu in pair.both:
        prepare_events(cpu)

    def receive(header, parameters):
        for cpu in pair.both:
            cpu.store(DATA+32, header+parameters)
        pair.call("lmp_decode", 0x1E1D04E, FIRST, DATA, DATA+80, DATA+81, DATA+82)
        return pair.factory.read(FIRST+124, "I")[0]

    for kind in range(3):
        voice = receive(b"\x56", bytes([7, 2, 4, 6, kind, 2]))
        require(pair.factory.read(voice+16, "HH") == ((kind+1)*10,)*2, "SCO lengths")
    pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)
    for features in (0, 32, 64, 96):
        for kind in (7, 38, 44, 55, 61, 12):
            for interval in (6, 12):
                for cpu in pair.both:
                    cpu.write(INFO+126, "B", features)
                parameters = pack("<8BHHBB", 4, 0xa7, 1, 2, interval, 4, 55, kind, 180, 120, 2, 0)
                voice = receive(b"\xfe\x0c", parameters)
                for cpu in pair.both:
                    require(take_event(cpu)[:3] == (16, 0x43545200, 1), "New synchronous link")
                    require(take_event(cpu) is None, "One event per allocation")
                require(pair.factory.read(voice+7, "B") == (7,), "Transport address")
                error = 0
                if (kind in (38, 44) and not features & 32) or (kind in (55, 61) and not features & 64):
                    error = 26
                if kind == 7 and interval != 6:
                    error = 32
                expected = bytes([254, 2, 127, 12, error]) if error else None
                require(pop(pair, link) == expected, "eSCO packet support")
                pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)

    # A counteroffer uses the existing record. Keep its twin address,
    # replace the receive parameters and check only the receive EDR rate.
    for features, allowed, denied in ((32, 44, 55), (64, 61, 38)):
        for cpu in pair.both:
            cpu.write(INFO+126, "B", features)
        first = pack("<8BHHBB", 5, 1, 0, 2, 6, 4, 7, 7, 30, 30, 2, 0)
        voice = receive(b"\xfe\x0c", first)
        for cpu in pair.both:
            require(take_event(cpu)[:3] == (16, 0x43545200, 1), "Initial voice request")
            cpu.write(voice+7, "B", 0xb1)
        for tx, rx, error in ((denied, allowed, 0), (allowed, denied, 26)):
            offer = pack("<8BHHBB", 6, 0xe3, 1, 4, 12, 2, tx, rx, 0x123, 0x101, 3, 1)
            require(receive(b"\xfe\x0c", offer) == voice, "Reuse synchronous record")
            for cpu in pair.both:
                require(take_event(cpu) is None, "No allocation event for counteroffer")
                require(cpu.read(voice+6, "10BHH") ==
                        (6, 0xb3, 1, 4, 12, 2, tx, rx, 3, 1, 0x123, 0x101),
                        "Preserve twin address and both proposed lengths")
                require(cpu.read(voice+1, "B") == (4 if error else 1,), "Counteroffer state")
            expected = bytes([254, 2, 127, 12, error]) if error else None
            require(pop(pair, link) == expected, "Check only the receive rate")
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)

    # Force a change of voice record while sending the rejection. The
    # decoder marks the record it finds after handing off the response.
    previous = pair.call("lmp_esco_open", 0x1E1CDA8, FIRST, result=True)
    current = pair.call("lmp_esco_open", 0x1E1CDA8, SECOND, result=True)
    for cpu in pair.both:
        def reject(owner, fields, opcode, extended, m=cpu):
            require((owner, opcode, extended) == (FIRST, 254, 2), "Extended rejection")
            m.write(FIRST+124, "I", current)
            m.write(current+24, "I", FIRST)
            m.write(SECOND+124, "I", previous)
            m.write(previous+24, "I", SECOND)

        cpu.hook(cpu.symbols.get("lmp_response", 0x1E1CCBA), reject)
    invalid = pack("<8BHHBB", 4, 7, 1, 2, 12, 2, 7, 7, 30, 30, 2, 0)
    require(receive(b"\xfe\x0c", invalid) == current, "Voice record replaced during rejection")
    require(pair.factory.read(previous+1, "B") == (0,), "Do not mark the old record")
    require(pair.factory.read(current+1, "B") == (4,), "Mark the current record as failed")

    # Count raw record differences separately from the six assigned bytes
    # and the per-CPU checks against the untouched producer stack.
    factory, linked = (port.submitted for port in pair.both)
    require(factory and all(not port.notifications for port in pair.both), "Voice event delivery")
    changes = sum(a != b for a, b in zip(factory, linked, strict=True))
    print(f"Voice notifications with different stack residue: {changes}/{len(factory)} on {elf}")
    return pair.results()


def voice_link(elf, app):
    pair, link = connected(elf, app, VoicePort)
    for cpu in pair.both:
        cpu.write(FIRST+40, "BBB", 10, 0, 1)
        cpu.write(FIRST+140, "I", cpu.symbols.get("lmp_slave", 0x1E1E152))
        cpu.write(link+39, "B", 8)
        prepare_events(cpu)
    return pair, link


def compare_local(elf, app):
    pair, link = voice_link(elf, app)

    def request(esco, local, peer, setting):
        for cpu in pair.both:
            cpu.write(FIRST+40, "BB", 14 if esco else 13, 87 if esco else 86)
            cpu.write(INFO+126, "B", local)
            cpu.write(FIRST+95, "B", peer)
        voice = pack("<IIH", 8000, 8000, setting)
        state = process(pair, command=0x428 if esco else 0x407, parameters=voice)
        require(state == (10, 84 if esco else 82), "Wait for synchronous link removal")
        return pop(pair, link)

    for esco in (False, True):
        # Local SCO uses fixed HV3. Extended voice needs EDR at both
        # ends, and only the low two setting bits select transparent mode.
        modes = product((0, 32), (0, 32), (0, 1, 2, 3, 0xff03)) if esco else [(32, 32, 3)]
        for local, peer, setting in modes:
            pdu = request(esco, local, peer, setting)
            voice, = pair.factory.read(FIRST+124, "I")
            require(voice and pair.factory.read(voice+1, "BB") == (2, 2 if esco else 0),
                    "Allocate the requested bearer")
            require(pair.factory.read(voice+24, "I") == (FIRST,), "Voice owner")
            mode = 3 if esco and setting & 3 == 3 else 2
            edr = esco and local and peer
            interval, window, size = (12, 4, 60) if edr else (6, 2, 30)
            kind = 38 if edr else 7 if esco else 2
            common = bytes((0, 0, 0, 0, interval, window, kind, kind))
            lengths = pack("<HH", size, size)
            expected = common + bytes((mode, 0)) + lengths
            require(pair.factory.load(voice+6, 14) == expected, "Negotiated parameters in RAM")
            if esco:
                frame = b"\xff\x0c" + common + lengths + bytes((mode, 0))
            else:
                frame = bytes((87, 0, 0, 0, 6, 2, 2))
            require(pdu == frame, "Synchronous request on the air")
            pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)

        # Reusing parameters clears only the local transport address.
        voice = pair.call("lmp_esco_open", 0x1E1CDA8, FIRST, result=True)
        for cpu in pair.both:
            cpu.store(voice+6, bytes([0xab])*14)
        request(esco, 0, 0, 0)
        require(pair.factory.read(voice+6, "4B") == (0, 0xa0, 0, 0), "Preserve the twin address")
        for cpu in pair.both:
            cpu.write(voice+24, "I", SECOND)
        before = pair.factory.load(voice, 28)
        rejection = request(esco, 32, 32, 3)
        require(pair.factory.load(voice, 28) == before, "Preserve parameters owned by a peer")
        require(rejection == (bytes((254, 2, 127, 12, 10)) if esco else bytes((8, 43))),
                f"Voice owner conflict {rejection}")
        for cpu in pair.both:
            cpu.write(voice+24, "I", FIRST)
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)

    # With no host request the local eSCO setup defaults to CVSD.
    for cpu in pair.both:
        cpu.write(FIRST+40, "BB", 14, 87)
    pair.call("lmp_process", 0x1E1F182, FIRST, 0, 0, budget=10000)
    require(pop(pair, link)[-2:] == bytes((2, 0)), "Default voice setting")
    return pair.results()


def compare_incoming(elf, app):
    pair, link = voice_link(elf, app)
    sco = bytes([86, 4, 2, 4, 6, 2, 2])
    esco = bytes([254, 12])+pack("<8BHHBB", 4, 7, 1, 2, 6, 2, 7, 7, 30, 30, 2, 0)
    for pdu, kind, state, reply in ((sco, 0, (13, 11), bytes([8, 43, 13])),
                                    (esco, 2, (14, 79), bytes([254, 2, 127, 12, 13]))):
        require(process(pair, pdu) == state, "Host decides")
        require(event(pair) == b"\4\x0a"+PEER+bytes([0, 0, 0, kind]), "Synchronous request")
        other_accept = 0x429 if kind == 0 else 0x409
        voice, = pair.factory.read(FIRST+124, "I")
        require(process(pair, command=other_accept) == state, "Ignore acceptance for the other bearer")
        require(pair.factory.read(FIRST+124, "I") == (voice,) and pop(pair, link) is None,
                "Keep the pending voice request without replying")
        process(pair, command=0x40a, parameters=pack("<I", 13))
        require(pop(pair, link) == reply, "Reject synchronous link")
        require(pair.factory.read(FIRST+124, "I") == (0,), "Release parameters")
    for pdu, command, state, reply in ((sco, 0x409, (13, 82), bytes([6, 43])),
                                        (esco, 0x429, (14, 84), bytes([254, 1, 127, 12]))):
        process(pair, pdu)
        event(pair)
        require(process(pair, command=command) == state, "Accept synchronous link")
        require(pop(pair, link) == reply, "Synchronous acceptance")
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)
    for kind in (7, 12, 13):
        parameters = pack("<8BHHBB", 4, 7, 1, 2, 6, 8, kind, 7, 30, 30, 2, 0)
        process(pair, b"\xfe\x0c"+parameters)
        event(pair)
        require(process(pair, command=0x429) == (14, 80), "Negotiate eSCO parameters")
        interval, length = (6, 30) if kind == 7 else (16, 80)
        adjusted = pack("<8BHHBB", 4, 7, 1, 2, interval, 2, kind, 7, length, length, 2, 1)
        require(pop(pair, link) == b"\xfe\x0c"+adjusted, "Reduced retransmission window")
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)
    for cpu in pair.both:
        for _ in range(5):
            require(take_event(cpu)[:3] == (16, 0x43545200, 1), "eSCO allocation")
        require(take_event(cpu) is None, "SCO sends no allocation event")
    pair.check("eSCO allocation notifications")
    return pair.results()


def compare_counteroffer(elf, app):
    pair, link = voice_link(elf, app)
    for cpu in pair.both:
        cpu.write(INFO+126, "B", 0x20)  # 2-EV3 supported
    for multiple, window in ((False, 6), (True, 4)):
        if multiple:
            open_link(pair, 1, 0)
        request = pack("<8BHHBB", 4, 7, 1, 2, 12, 8, 38, 38, 60, 60, 2, 0)
        require(process(pair, b"\xfe\x0c"+request) == (14, 79), "Ask the host about 2-EV3")
        require(event(pair) == b"\x04\x0a"+PEER+bytes((0, 0, 0, 2)), "Host voice request")
        require(process(pair, command=0x429) == (14, 80), "Wait for the peer counteroffer reply")
        adjusted = pack("<8BHHBB", 4, 7, 1, 2, 12, window, 38, 38, 60, 60, 2, 1)
        require(pop(pair, link) == b"\xfe\x0c"+adjusted, "Reserve slots for the other ACL link")
        require(process(pair, bytes((254, 1, 127, 13))) == (14, 80), "Ignore unrelated acceptance")
        voice, = pair.factory.read(FIRST+124, "I")
        require(pair.factory.read(voice+1, "B") == (1,), "Still negotiating")

        reply = bytes((254, 1, 127, 12))
        if not multiple:
            require(process(pair, reply) == (14, 84), "Peer accepted the new window")
            require(pop(pair, link) is None, "No acknowledgement of an acceptance")
            pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)
            require(pair.factory.read(DESCRIPTOR, "4I") == (0x400001, link, 9, 0),
                    "Ask the controller to open the negotiated voice channel")
        else:
            # Isolate the role transition. The common decoder would put
            # a new incoming request back in the ACL connected stage.
            require(advance(pair, 254, 12, slave=True) == (14, 84), "Peer offered parameters")
            require(pop(pair, link) == reply, "Accept the revised request")
        require(pair.factory.read(voice+1, "B") == (3,), "Voice parameters accepted")
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)
    return pair.results()


def compare_remove(elf, app):
    pair, link = voice_link(elf, app)
    for esco, accepted in product((False, True), repeat=2):
        voice = pair.call("lmp_esco_open", 0x1E1CDA8, FIRST, result=True)
        handle, = pair.factory.read(voice, "B")
        kind, step = (2, 84) if esco else (0, 82)
        for cpu in pair.both:
            cpu.write(voice+1, "BB", 3, kind)
            cpu.write(FIRST+40, "BB", 14 if esco else 13, step + accepted)

        if esco:
            reply = bytes((254, 1, 127, 13))
            packet = reply if accepted else bytes((254, 13, 5, 22))
        else:
            reply = bytes((6, 44))
            packet = reply if accepted else bytes((88, 5, 22))
        require(process(pair, packet) == (10, step + accepted), "Return to the ACL connection")
        require(pair.factory.read(FIRST+124, "I") == (0,), "Free synchronous parameters")
        if not accepted:
            require(pop(pair, link) == reply, "Acknowledge peer removal first")
        require(pop(pair, link) == bytes((91, 5)), "Restore five ACL slots")
        require(pop(pair, link) is None, "No further slot negotiation")

        # On the wire SCO and eSCO use different fields. The factory
        # reports that same byte even when it contains an accepted opcode.
        reason = packet[3 if esco else 1]
        expected = bytes((5, 11, 0, handle, 0, reason, kind)) + PEER
        require(event(pair) == expected, "Disconnection event from the incoming PDU")
    return pair.results()
