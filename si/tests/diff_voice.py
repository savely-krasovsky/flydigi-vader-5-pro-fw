"""Synchronous packet mapping, DMA banks and slot timer handoff."""

from itertools import product

from diff_classic_start import VOICE
from diff_classic_clock import CLOCK, STATE, SLOTS, fire
from diff_discovery import DATA
from diff_exchange import EXCHANGE, FRAMES
from diff_sniff import LINKS, setup
from machine import require


def compare(elf, app):
    pair = setup(elf, app)
    for type_id in range(256):
        pair.call("radio_voice_type", 0x1E268D2, type_id, result=True)
    for i in (0, 1, 2):
        pair.call("radio_voice_disable", 0x1E22FB8, i)
    for mask in (0, 1, 2, 3, 7):
        pair.call("radio_voice_slots", 0x1E22FDC, mask)
    for interval, timing, offset in product((2, 4, 6, 12, 24), (0, 2), range(2)):
        for cpu in pair.both:
            cpu.write(LINKS+256, "I", DATA)
            cpu.write(DATA+54, "BBB", timing, offset, interval)
            cpu.write(FRAMES+48, "I", 11)
        for now in (0, 1, 2, 5, 6, 14, 1000, 0x3ffffff, 0x7ffffff):
            for cpu in pair.both:
                cpu.regs[CLOCK] = now
            pair.call("radio_voice_delay", 0x1E2601C, LINKS, result=True)
    return pair.results()


def open_voice(pair, link_type, transmit, receive):
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.write(FRAMES+12, "BB", 3, 0)
        cpu.write(FRAMES+48, "I", 4)
        cpu.write(DATA, "10BHH", 9, 0x72, 2, 4, 12, 2, transmit, receive, 2, 0, 32, 60)
    pair.call("radio_voice_open", 0x1E26904, LINKS, DATA, link_type, budget=50000)
    voice, = pair.factory.read(LINKS+256, "I")
    require(voice, "Synchronous link allocated")
    rx, tx = pair.factory.read(voice+32, "II"), pair.factory.read(voice+40, "II")
    for i in (0, 1):
        require(pair.factory.load(tx[i]+24, 60) == b"\xaa"*60, "Initial voice sample")
        require(pair.factory.regs[VOICE+12] >> (16*i) & 65535 == tx[i]+24-EXCHANGE, "TX address")
        require(pair.factory.regs[VOICE+16] >> (16*i) & 65535 == rx[i]+32-EXCHANGE, "RX address")
    return voice


def compare_links(elf, app):
    pair = setup(elf, app)
    pair.call("radio_voice_close", 0x1E2306A, LINKS)
    pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    for link_type, tx, rx in ((0, 0, 2), (0, 1, 1), (2, 7, 12), (2, 38, 61), (2, 44, 55)):
        voice = open_voice(pair, link_type, tx, rx)
        require(pair.factory.read(STATE+96, "B") == (7,), "Two voice timers")
        require(pair.factory.regs[SLOTS+8] == 102, "Initial delay")
        fire(pair, 102, 2)
        require(pair.factory.read(voice+5, "B") == (20,), "First voice anchor")
        extra = pair.call("bt_malloc", 0x1E1C952, 20, result=True)
        pending = pair.call("transmit_alloc", 0x1E1CB4C, 30, result=True)
        for cpu in pair.both:
            cpu.write(voice+72, "I", extra)
            cpu.write(voice+48, "I", pending)
        packet = pair.call("receive_alloc", 0x1E1DE40, 0, 30, result=True)
        pair.call("receive_enqueue", 0x1E1DEA6, voice+24, packet)
        packet = pair.call("transmit_alloc", 0x1E1CB4C, 30, result=True)
        pair.call("list_add_tail", 0x1E0E274, packet+12, voice+16)
        pair.call("radio_voice_close", 0x1E2306A, LINKS, budget=50000)
        require(pair.factory.read(STATE+96, "B") == (1,), "Voice timers released")
        require(pair.factory.read(LINKS+256, "I") == (0,), "Synchronous link released")
    return pair.results()
