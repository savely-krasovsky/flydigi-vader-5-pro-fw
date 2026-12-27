"""Controller packet and radio transitions around the BR/EDR SDK calls."""

from diff_discovery import DATA, RANDOM, event, intervals
from diff_lmp_release import connected
from diff_sniff import FIRST, pop
from machine import require


def compare(elf, app):
    pair, link = connected(elf, app)
    for cpu in pair.both:
        cpu.regs[RANDOM] = 0x78563412
    for length in range(33):
        pair.call("random_fill_words", 0x1E1CABC, DATA+1, length)
        require(pair.factory.load(DATA+1, length) == (bytes.fromhex("12345678")*8)[:length],
                "Word reads including tail")
    pair.call("lmp_random", 0x1E1CE26, DATA)
    pair.call("lmp_cipher_open", 0x1E276AE, FIRST)
    cipher, = pair.factory.read(FIRST+128, "I")
    require(cipher != 0, "Authentication state")
    pair.windows += ((cipher, 69),)
    pair.call("lmp_initial_random", 0x1E27688, FIRST, DATA)
    for reason in (5, 35, 0x105, 0xFF23):
        pair.call("lmp_challenge_rejected", 0x1E273EE, FIRST, reason)
        status = reason & 255
        require(event(pair) == bytes([6, 3, 0 if status == 35 else status, 8, 0]), "HCI status")
    for role in (0, 1):
        for state in (0, 4, 32, 36):
            for cpu in pair.both:
                cpu.write(FIRST+42, "B", role)
                cpu.write(FIRST+78, "B", state)
            pair.call("lmp_encryption_timeout", 0x1E2720C, FIRST)
            expected = bytes([30 | role, 1]) if not state else None
            require(pop(pair, link) == expected, "Mode request timeout")
        pair.call("lmp_receive_pause", 0x1E27234, FIRST)
        require(pop(pair, link) == (bytes([254, 23]) if role else None), "Pause acknowledgement")
    pair.call("lmp_receive_mode", 0x1E277F8, FIRST)
    require(pop(pair, link) == bytes([6, 15]), "Mode accepted")
    pair.call("lmp_receive_size", 0x1E27824, FIRST, 16)
    require(pop(pair, link) == bytes([6, 16]), "Key size accepted")
    for cpu in pair.both:
        cpu.write(FIRST+78, "H", 0)
    pair.call("lmp_start_accepted", 0x1E27380, FIRST)
    pair.call("lmp_start_accepted", 0x1E27380, FIRST)
    require(event(pair) == bytes.fromhex("30 03 00 0800"), "Refresh report")
    pair.call("lmp_receive_stop", 0x1E278BC, FIRST)
    require(pop(pair, link) == bytes([6, 18]), "Stop accepted")
    pair.call("lmp_stop_accepted", 0x1E273BE, FIRST)
    for status in (0x0102, 0x8041, 0x2000):
        for cpu in pair.both:
            cpu.write(FIRST+78, "H", status)
        pair.call("lmp_receive_mode", 0x1E277F8, FIRST)
        require(pop(pair, link) == bytes([6, 15]), "Mode accepted")
        require(pair.factory.read(FIRST+78, "H") == (status | 0x20,), "Requested mode")
        pair.call("lmp_stop_accepted", 0x1E273BE, FIRST)
        require(pair.factory.read(FIRST+78, "H") == (status | 0x1020,), "Pending resume")
        pair.call("lmp_start_accepted", 0x1E27380, FIRST)
        require(pair.factory.read(FIRST+78, "H") == (4,), "Complete status update")
    return pair.results()


def compare_sdk(elf, app):
    pair, link = connected(elf, app)
    for cpu in pair.both:
        cpu.regs[RANDOM] = 0x9a3f4567
        cpu.store(DATA, bytes(range(16)))
        cpu.store(FIRST+58, bytes(range(32, 48)))
        cpu.write(FIRST+74, "B", 16)
        cpu.write(FIRST+41, "B", 64)
        cpu.write(FIRST+78, "H", 0x0442)
    pair.call("lmp_receive_challenge", 0x1E27734, FIRST, DATA, budget=150000)
    require(pop(pair, link) is None, "Deferred challenge")
    require(pair.factory.read(FIRST+78, "H") == (0x04C2,), "Preserve other mode flags")
    cipher, = pair.factory.read(FIRST+128, "I")
    pair.windows += ((cipher, 69),)
    for cpu in pair.both:
        cpu.write(FIRST+41, "B", 0)
    pair.call("lmp_receive_challenge", 0x1E27734, FIRST, DATA, budget=150000)
    response = pop(pair, link)
    require(len(response) == 5 and response[0] == 24, "Authentication response")
    require(intervals(pair) == [200], "Single mode request deadline")
    pair.call("lmp_receive_mode", 0x1E277F8, FIRST)
    require(intervals(pair) == [], "Mode request cancels deadline")
    pop(pair, link)
    pair.call("lmp_receive_response", 0x1E27774, FIRST, DATA, budget=150000)
    require(event(pair) == bytes.fromhex("06 03 05 0800"), "Incorrect response")
    for cpu in pair.both:
        cpu.store(DATA+16, cpu.load(cipher+64, 4))
    pair.call("lmp_receive_response", 0x1E27774, FIRST, DATA+16, budget=150000)
    require(intervals(pair) == [200], "Mode request after authentication")
    pair.call("lmp_receive_start", 0x1E27862, FIRST, DATA, budget=150000)
    require(pop(pair, link) == bytes([6, 17]), "Start acknowledged")
    for state in (0, 32):
        for cpu in pair.both:
            cpu.write(FIRST, "B", 1)
            cpu.write(FIRST+78, "B", state)
        pair.call("lmp_start_encryption", 0x1E28188, FIRST, budget=150000)
        require(pop(pair, link) == bytes([35 if state else 34])+bytes.fromhex("67453f9a")*4,
                "Start request origin")
    pair.call("lmp_stop_accepted", 0x1E273BE, FIRST)
    for pending in (True, False):
        pair.call("lmp_receive_resume", 0x1E27252, FIRST, budget=150000)
        require(bool(pop(pair, link)) == pending, "Single resume request")
    return pair.results()
