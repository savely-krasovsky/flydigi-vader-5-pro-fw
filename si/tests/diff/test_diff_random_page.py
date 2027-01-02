"""The Classic vendor search command and the actual scan scheduler."""

from collections import Counter

from addresses import at, field, size
from machine import require
from test_diff_classic_clock import CLOCK
from test_diff_discovery import ALARM, CURRENT, DATA, PATTERN, PEER, SEARCH, command, event, setup
from test_diff_exchange import ALLOCATED, BASE, EXCHANGE
from test_diff_radio_link import open_link

SEARCH_OPS = at("search_ops")


def search_pair(elf, app):
    pair = setup(elf, app)
    ops = pair.address("search_ops")
    pair.bind_pointer(SEARCH_OPS, "search_start")
    pair.bind_pointer(at("search_ops", "stop"), "search_pause")
    pair.windows += ((ops, size("search_ops")),)
    return pair


def test_random_page(elf, app):
    counts, coverage = Counter(), set()
    for now, timeout in ((0, 0), (23, 1), (0x7fffff0, 1200), (400, 0xffffffff)):
        pair = search_pair(elf, app)
        pair.windows += ((DATA, 24),)
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.store(at("hci_info", "address"), PEER[::-1])
        pair.call("radio_access_parity", DATA+8, DATA)
        command(pair, 0xfc02, PEER + timeout.to_bytes(4, "little"))
        require(event(pair) == bytes.fromhex("0e 04 01 02fc 00"), "Search command")
        item = pair.read_pointer(SEARCH)
        require(item and pair.factory.read(CURRENT, "I") == (item + field("RandomPage.activity"),),
                "Search owns the radio")
        expected = (now+((timeout*1000) & 0xffffffff)//625) & 0x7ffffff if timeout else 0
        require(pair.factory.read(item + field("RandomPage.timeout"), "I") == (expected,),
                "Search timeout")
        parity = pair.factory.load(DATA+8, 5)
        pattern = bytes(b ^ 255 for b in parity[:4])
        require(pair.factory.load(item + field("RandomPage.remote.peer.parity"), 5) ==
                pattern + parity[4:], "Search address parity")
        require(pair.factory.load(item + field("RandomPage.response"), 18) == pattern + bytes(14),
                "Search frame")
        require(pair.factory.regs[ALARM] == now+64, "Search alarm")
        pair.call("radio_random_page", DATA, 4)
        require(pair.factory.read(ALLOCATED, "B") == (1,), "Duplicate request")
        change_gain_owner(pair, item)
        for _ in range(6):
            pair.call("search_pause", item + field("RandomPage.activity"), result=True)
            pair.call("search_start", item + field("RandomPage.activity"), result=True)
        for cpu in pair.both:
            cpu.reads[CLOCK] = [(now+i) & 0x7ffffff for i in range(12)]
        for _ in range(2):
            pair.call("radio_stop_random_page", budget=50000)
        require(pair.factory.read(SEARCH, "I") == (0,), "Search cancelled")
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Search frame released")
        counts += pair.counts
        coverage.update(pair.factory.coverage())
    pair = search_pair(elf, app)
    change_search_owner(pair, BASE)
    change_search_owner(pair, CLOCK)
    open_link(pair, 0, 0)
    second = open_link(pair, 1, 1)
    pair.call("radio_random_page", DATA, 100)
    require(pair.factory.read(SEARCH, "I") == (0,), "Two links exclude search")
    # A link without a frame no longer occupies a search slot. Deny the
    # request storage once, then retry with the same active connection.
    frame = pair.read_pointer(second + field("RadioLink.frame"))
    for cpu in pair.both:
        cpu.write(second + field("RadioLink.frame"), "I", 0)
    pair.call("radio_frame_release", frame)
    reservation = pair.call("bt_malloc", 2960, result=True)
    require(reservation, "Reserve the TX pool")
    pair.call("radio_random_page", DATA, 100)
    require(pair.factory.read(SEARCH, "I") == (0,), "No search without storage")
    require(pair.factory.read(ALLOCATED, "B") == (1,), "Search returned its frame")
    pair.call("bt_free", reservation)
    pair.call("radio_random_page", DATA, 100)
    require(pair.factory.read(SEARCH, "I")[0] and pair.factory.read(ALLOCATED, "B") == (3,),
            "Search alongside one active link")
    return counts+pair.counts, coverage | pair.factory.coverage()


def change_gain_owner(pair, item):
    # Gain belongs to the request which set the search channel. The
    # current owner receives the active indication after frame selection.
    pair.call("search_pause", item + field("RandomPage.activity"), result=True)
    replacement = pair.call("bt_malloc", size("RandomPage"), result=True)
    pair.bind_request(SEARCH, replacement)
    gain, = pair.factory.read(item, "B")
    for cpu in pair.both:
        cpu.store(replacement, cpu.load(item, size("RandomPage")))

        def switch(address, width, write, value, cpu=cpu):
            if address == PATTERN and not write:
                cpu.write(SEARCH, "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("search_start", item + field("RandomPage.activity"), result=True)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(SEARCH, "I", item)
    require(pair.factory.read(item, "B") == ((gain+1) % 6,), "Original search gain advanced")
    require(pair.factory.read(replacement, "B") == (gain,), "New search gain unchanged")
    require(pair.factory.read(replacement + field("RandomPage.state"), "B") == (2,),
            "New search active")
    pair.call("bt_free", replacement)


def change_search_owner(pair, register):
    # Reassign during DMA setup or during the subsequent clock read.
    replacement = pair.call("bt_malloc", size("RandomPage"), result=True)
    pair.bind_request(SEARCH, replacement)
    previous = []
    for cpu in pair.both:
        cpu.reads.clear()
        cpu.regs[CLOCK] = 512

        def switch(address, width, write, value, cpu=cpu):
            if address == register and not write:
                item, = cpu.read(SEARCH, "I")
                if item and item != cpu.at(replacement):
                    previous.append(cpu.origin(item))
                    if cpu.factory:
                        pair.bind_request(SEARCH, item)
                    if register == CLOCK:
                        # The new owner already has a pending search activity.
                        cpu.store(replacement, cpu.load(item, size("RandomPage")))
                        cpu.write(replacement + field("RandomPage.activity"), "6B3H4I", 1, 0, 0, 1,
                                  1, 0, 512, 100, 0,
                                  0, 0, 0, cpu.symbols["search_ops"])
                    cpu.write(SEARCH, "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("radio_random_page", DATA, 100)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.reads[CLOCK] = list(range(1000, 1012))
    require(len(previous) == 2 and previous[0] == previous[1], "Initial search owners agree")
    if register == BASE:
        frame = pair.read_pointer(replacement + field("RandomPage.frame"))
        old = previous[0] + field("RandomPage.received") - EXCHANGE
        require(pair.factory.read(frame + field("RadioFrame.lmp_rx_pointer"), "HH") == (old, old),
                "Search LMP buffer")
        require(pair.factory.read(frame + field("RadioFrame.rx_pointer"), "HH") ==
                (old, replacement + field("RandomPage.received")-EXCHANGE),
                "Search RX buffer change")
    else:
        require(pair.factory.read(previous[0] + field("RandomPage.timeout"), "I") == (672,),
                "Pending search timeout")
        require(pair.factory.read(replacement + field("RandomPage.timeout"), "I") == (0,),
                "New search has no timeout")
    require(pair.factory.read(CURRENT, "I") == (replacement + field("RandomPage.activity"),),
            "Replacement now owns radio")
    pair.call("radio_stop_random_page", budget=50000)
    pair.call("bt_free", pair.named_pointer(previous[0], pair.moved(previous[0])))
