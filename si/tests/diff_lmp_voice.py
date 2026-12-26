"""Synchronous connection allocation, negotiation and controller notifications."""

from struct import pack

from diff_discovery import DATA, INFO, PEER, event
from diff_lmp_release import connected
from diff_sniff import FIRST, pop
from events import prepare_events, take_event
from machine import require

HANDLE = 0x4EC4


def compare(elf, app):
    pair, link = connected(elf, app)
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
    return pair.results()


def compare_parameters(elf, app):
    pair, link = connected(elf, app)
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
    return pair.results()
