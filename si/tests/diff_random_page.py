"""The Classic vendor search command and the actual scan scheduler."""

from collections import Counter

from diff_classic_clock import CLOCK
from diff_discovery import ALARM, CURRENT, DATA, INFO, PEER, command, event, setup
from diff_exchange import ALLOCATED
from diff_radio_link import open_link
from machine import require

SEARCH = 0x4F6C


def compare(elf, app):
    counts, coverage = Counter(), set()
    for now, timeout in ((0, 0), (23, 1), (0x7fffff0, 1200), (400, 0xffffffff)):
        pair = setup(elf, app)
        pair.windows += ((0x1E21798, 8), (DATA, 24))
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.store(INFO+115, PEER[::-1])
        pair.call("radio_access_parity", 0x1E1C998, DATA+8, DATA)
        command(pair, 0xfc02, PEER + timeout.to_bytes(4, "little"))
        require(event(pair) == bytes.fromhex("0e 04 01 02fc 00"), "Search command")
        item, = pair.factory.read(SEARCH, "I")
        require(item and pair.factory.read(CURRENT, "I") == (item+60,), "Search owns the radio")
        expected = (now+((timeout*1000) & 0xffffffff)//625) & 0x7ffffff if timeout else 0
        require(pair.factory.read(item+56, "I") == (expected,), "Search timeout")
        parity = pair.factory.load(DATA+8, 5)
        pattern = bytes(b ^ 255 for b in parity[:4])
        require(pair.factory.load(item+98, 5) == pattern + parity[4:], "Search address parity")
        require(pair.factory.load(item+35, 18) == pattern + bytes(14), "Search frame")
        require(pair.factory.regs[ALARM] == now+64, "Search alarm")
        pair.call("radio_random_page", 0x1E21C3E, DATA, 4)
        require(pair.factory.read(ALLOCATED, "B") == (1,), "Duplicate request")
        for _ in range(6):
            pair.call("search_pause", 0x1E2644A, item+60, result=True)
            pair.call("search_start", 0x1E2636C, item+60, result=True)
        for cpu in pair.both:
            cpu.reads[CLOCK] = [(now+i) & 0x7ffffff for i in range(12)]
        for _ in range(2):
            pair.call("radio_stop_random_page", 0x1E23F06, budget=50000)
        require(pair.factory.read(SEARCH, "I") == (0,), "Search cancelled")
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Search frame released")
        counts += pair.counts
        coverage.update(pair.factory.coverage())
    pair = setup(elf, app)
    for index in range(2):
        open_link(pair, index, index)
    pair.call("radio_random_page", 0x1E21C3E, DATA, 100)
    require(pair.factory.read(SEARCH, "I") == (0,), "Two links exclude search")
    return counts+pair.counts, coverage | pair.factory.coverage()
