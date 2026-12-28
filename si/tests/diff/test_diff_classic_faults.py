"""Fatal Classic controller errors, including the actual interrupt-locked halt."""

from collections import Counter

from addresses import at, field
from kernel import check_assert_halt
from machine import require
from test_diff_discovery import DATA, PEER, DiscoveryPort
from test_diff_exchange import EXCHANGE
from test_diff_lmp_release import connected
from test_diff_radio_link import open_link
from test_diff_sniff import FIRST, SECOND, classic


def deny_malloc(pair):
    """Fail the heap request and record its size for each controller."""
    for cpu in pair.both:
        def deny(size, *_, machine=cpu):
            machine.events.append(size)
            return 0

        cpu.hook(cpu.symbols["malloc"], deny)


def halt(pair, name, *args):
    """Run an ordinary function entry and stop only after its assertion has halted."""
    class Halted(Exception):
        pass

    for cpu in pair.both:
        def assertion(*_, device=cpu):
            check_assert_halt(device)
            raise Halted

        cpu.cpu.set_reg("icfg", 0x300)
        cpu.hook(cpu.symbols["cpu_assert_debug"], assertion)
        try:
            cpu.call(cpu.symbols[name], *args, budget=50000)
        except Halted:
            continue
        raise AssertionError(f"Expected {name} to halt")
    pair.check(name)


def test_classic_faults(elf, app):
    counts, covered = Counter(), set()

    def check(pair, name, *args):
        halt(pair, name, *args)
        calls, reached = pair.results()
        counts.update(calls)
        covered.update(reached)

    # Check the last allowed DMA offset and the first rejected one on
    # the live exchange base. Neither API dereferences the input pointer.
    for name, args in (("radio_tx_pointer", ()), ("radio_tx_prepare", (1, 2, 3))):
        for bank in (0, 1):
            pair, link = connected(elf, app, DiscoveryPort)
            frame, = pair.factory.read(link + field("RadioLink.frame"), "I")
            pair.call(name, frame, bank, EXCHANGE+0x7FFE, *args)
            require(pair.factory.read(frame + field(f"RadioFrame.tx_pointer[{bank}]"), "H") ==
                    (0x7FFE,), "Last TX offset")
            before = pair.factory.load(frame, 180)
            # A premature header or link-control write must be visible
            # even if the DMA pointer itself has not yet been published.
            changed = (17, 1, 6) if args else ()
            check(pair, name, frame, bank, EXCHANGE+0x7FFF, *changed)
            require(pair.factory.load(frame, 180) == before, "Reject TX offset before publication")

    # No connection matches the requested handle or address.
    for name in ("lmp_handle_request", "lmp_address_request"):
        pair, _ = connected(elf, app, DiscoveryPort)
        for cpu in pair.both:
            cpu.store(DATA, PEER[::-1])
        check(pair, name, DATA, DATA+32)

    pair, _ = connected(elf, app, DiscoveryPort)
    deny_malloc(pair)
    check(pair, "lmp_role_open", FIRST)
    for cpu in pair.both:
        require(cpu.events == [20] and cpu.read(classic("role_switch"), "I") == (0,),
                "No partial role change on allocation failure")

    pair, link = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("link"), "I", 0)
    check(pair, "lmp_role_result", link, 1)

    pair, _ = connected(elf, app, DiscoveryPort)
    check(pair, "receive_limit", 2, 50)
    pair, _ = connected(elf, app, DiscoveryPort)
    # Exhaust the slot timers through their normal allocation path.
    used, = pair.factory.read(at("baseband", "timers_used"), "B")
    for index in range(8):
        if used & (1 << index):
            continue
        require(pair.call("slot_timer_allocate", result=True) == index, "Reserve timer")
    check(pair, "slot_timer_allocate")
    require(pair.factory.read(at("baseband", "timers_used"), "B") == (0xFF,),
            "Keep all timers occupied")

    pair, _ = connected(elf, app, DiscoveryPort)
    open_link(pair, 1, 1)
    frame = pair.call("radio_frame_alloc", result=True)
    check(pair, "radio_open_link", frame, DATA, 0, 0)
    pair, _ = connected(elf, app, DiscoveryPort)
    check(pair, "classic_sleep_resume", 0, 0)

    pair, _ = connected(elf, app, DiscoveryPort)
    check(pair, "sniff_next", FIRST)
    pair, _ = connected(elf, app, DiscoveryPort)
    pair.call("sniff_open", FIRST)
    check(pair, "sniff_separation", FIRST, SECOND)
    pair, link = connected(elf, app, DiscoveryPort)
    pair.call("sniff_open", FIRST)
    for cpu in pair.both:
        cpu.write(link + field("RadioLink.mode_flags"), "B", 4)
    check(pair, "sniff_sleep", FIRST)

    for name in ("radio_voice_retry", "radio_voice_anchor"):
        pair, link = connected(elf, app, DiscoveryPort)
        check(pair, name, link)
    pair, _ = connected(elf, app, DiscoveryPort)
    voice = pair.call("lmp_esco_open", FIRST, result=True)
    check(pair, "lmp_esco_open", FIRST)
    require(voice and pair.factory.read(classic("esco"), "I") == (voice,),
            "Keep existing eSCO owner")

    pair, _ = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.store(DATA, bytes(208))
        cpu.write(DATA, "BBB", 4, 0, 1)
    check(pair, "lmp_select_protocol", DATA)
    require(pair.factory.read(DATA + field("PairingState.protocol"), "B") == (255,),
            "Unsupported I/O capability")
    pair, _ = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("phase"), "BB", 7, 44)
    check(pair, "lmp_master_encrypt", FIRST, 30, 0, DATA)
    pair, _ = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("phase"), "BB", 6, 78)
    check(pair, "lmp_slave_pair", FIRST, 8, 130, DATA, DATA+64)

    # Each entry needs a fresh allocation from the same receive pool.
    for name, stage, step, command, args in (
            ("lmp_initial_random", 0, 0, 0, (DATA,)),
            ("lmp_cipher_open", 0, 0, 0, ()),
            ("lmp_receive_challenge", 0, 0, 0, (DATA,)),
            ("lmp_master_key", 1, 34, 0, (0,)),
            ("lmp_master_pin", 3, 65, 0x40d, (0, 0, DATA, DATA+64)),
            ("lmp_master_pair", 5, 66, 0x42b, (0, 0, DATA, DATA+64))):
        pair, _ = connected(elf, app, DiscoveryPort)
        full = pair.call("lmp_malloc", 12216, result=True, budget=50000)
        require(full, "Fill the RX pool")
        for cpu in pair.both:
            cpu.write(classic("phase"), "BB", stage, step)
            cpu.write(DATA+64, "I", command)
        check(pair, name, FIRST, *args)
    return counts, covered
