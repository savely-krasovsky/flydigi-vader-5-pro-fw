"""Fatal Classic controller errors, including the actual interrupt-locked halt."""

from collections import Counter

from diff_classic_clock import STATE
from diff_discovery import DATA, PEER
from diff_exchange import EXCHANGE
from diff_lmp_release import DecoderPort, connected
from diff_radio_link import open_link
from diff_sniff import FIRST, SECOND
from kernel import check_assert_halt
from machine import require


def deny_malloc(pair):
    """Fail the heap request and record its size for each controller."""
    for cpu in pair.both:
        def deny(size, *_, machine=cpu):
            machine.events.append(size)
            return 0

        cpu.hook(cpu.symbols.get("malloc", 0x1E2E53E), deny)


def halt(pair, name, address, *args):
    """Run an ordinary function entry and stop only after its assertion has halted."""
    class Halted(Exception):
        pass

    for cpu in pair.both:
        def assertion(*_, device=cpu):
            check_assert_halt(device)
            raise Halted

        cpu.cpu.set_reg("icfg", 0x300)
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), assertion)
        try:
            cpu.call(cpu.symbols.get(name, address), *args, budget=50000)
        except Halted:
            continue
        raise AssertionError(f"Expected {name} to halt")
    pair.check(name)


def compare(elf, app):
    counts, covered = Counter(), set()

    def check(pair, *args):
        halt(pair, *args)
        calls, reached = pair.results()
        counts.update(calls)
        covered.update(reached)

    # Check the last allowed DMA offset and the first rejected one on
    # the live exchange base. Neither API dereferences the input pointer.
    for name, entry, args in (("radio_tx_pointer", 0x1E233E6, ()),
                              ("radio_tx_prepare", 0x1E22280, (1, 2, 3))):
        for bank in (0, 1):
            pair, link = connected(elf, app, DecoderPort)
            frame, = pair.factory.read(link+228, "I")
            pair.call(name, entry, frame, bank, EXCHANGE+0x7FFE, *args)
            require(pair.factory.read(frame+24+2*bank, "H") == (0x7FFE,), "Last TX offset")
            before = pair.factory.load(frame, 180)
            # A premature header or link-control write must be visible
            # even if the DMA pointer itself has not yet been published.
            changed = (17, 1, 6) if args else ()
            check(pair, name, entry, frame, bank, EXCHANGE+0x7FFF, *changed)
            require(pair.factory.load(frame, 180) == before, "Reject TX offset before publication")

    # No connection matches the requested handle or address.
    for name, address in (("lmp_handle_request", 0x1E200E2), ("lmp_address_request", 0x1E200C8)):
        pair, _ = connected(elf, app, DecoderPort)
        for cpu in pair.both:
            cpu.store(DATA, PEER[::-1])
        check(pair, name, address, DATA, DATA+32)

    pair, _ = connected(elf, app, DecoderPort)
    deny_malloc(pair)
    check(pair, "lmp_role_open", 0x1E1CF7E, FIRST)
    for cpu in pair.both:
        require(cpu.events == [20] and cpu.read(FIRST+132, "I") == (0,),
                "No partial role change on allocation failure")

    pair, link = connected(elf, app, DecoderPort)
    for cpu in pair.both:
        cpu.write(FIRST+116, "I", 0)
    check(pair, "lmp_role_result", 0x1E1E8EE, link, 1)

    pair, _ = connected(elf, app, DecoderPort)
    check(pair, "receive_limit", 0x1E1F346, 2, 50)
    pair, _ = connected(elf, app, DecoderPort)
    # Exhaust the slot timers through their normal allocation path.
    used, = pair.factory.read(STATE+96, "B")
    for index in range(8):
        if used & (1 << index):
            continue
        require(pair.call("slot_timer_allocate", 0x1E21C0A, result=True) == index, "Reserve timer")
    check(pair, "slot_timer_allocate", 0x1E21C0A)
    require(pair.factory.read(STATE+96, "B") == (0xFF,), "Keep all timers occupied")

    pair, _ = connected(elf, app, DecoderPort)
    open_link(pair, 1, 1)
    frame = pair.call("radio_frame_alloc", 0x1E21888, result=True)
    check(pair, "radio_open_link", 0x1E23FF6, frame, DATA, 0, 0)
    pair, _ = connected(elf, app, DecoderPort)
    check(pair, "classic_sleep_resume", 0x1E265C8, 0, 0)

    pair, _ = connected(elf, app, DecoderPort)
    check(pair, "sniff_next", 0x1E27468, FIRST)
    pair, _ = connected(elf, app, DecoderPort)
    pair.call("sniff_open", 0x1E2741A, FIRST)
    check(pair, "sniff_separation", 0x1E274AA, FIRST, SECOND)
    pair, link = connected(elf, app, DecoderPort)
    pair.call("sniff_open", 0x1E2741A, FIRST)
    for cpu in pair.both:
        cpu.write(link+43, "B", 4)
    check(pair, "sniff_sleep", 0x1E26FFE, FIRST)

    for name, address in (("radio_voice_retry", 0x1E25E94), ("radio_voice_anchor", 0x1E2633A)):
        pair, link = connected(elf, app, DecoderPort)
        check(pair, name, address, link)
    pair, _ = connected(elf, app, DecoderPort)
    voice = pair.call("lmp_esco_open", 0x1E1CDA8, FIRST, result=True)
    check(pair, "lmp_esco_open", 0x1E1CDA8, FIRST)
    require(voice and pair.factory.read(FIRST+124, "I") == (voice,), "Keep existing eSCO owner")

    pair, _ = connected(elf, app, DecoderPort)
    for cpu in pair.both:
        cpu.store(DATA, bytes(208))
        cpu.write(DATA, "BBB", 4, 0, 1)
    check(pair, "lmp_select_protocol", 0x1E1DD84, DATA)
    require(pair.factory.read(DATA+196, "B") == (255,), "Unsupported I/O capability")
    pair, _ = connected(elf, app, DecoderPort)
    for cpu in pair.both:
        cpu.write(FIRST+40, "BB", 7, 44)
    check(pair, "lmp_master_encrypt", 0x1E281E8, FIRST, 30, 0, DATA)
    pair, _ = connected(elf, app, DecoderPort)
    for cpu in pair.both:
        cpu.write(FIRST+40, "BB", 6, 78)
    check(pair, "lmp_slave_pair", 0x1E27AF2, FIRST, 8, 130, DATA, DATA+64)

    # Each entry needs a fresh allocation from the same receive pool.
    for name, address, stage, step, command, args in (
            ("lmp_initial_random", 0x1E27688, 0, 0, 0, (DATA,)),
            ("lmp_cipher_open", 0x1E276AE, 0, 0, 0, ()),
            ("lmp_receive_challenge", 0x1E27734, 0, 0, 0, (DATA,)),
            ("lmp_master_key", 0x1E280B2, 1, 34, 0, (0,)),
            ("lmp_master_pin", 0x1E282D0, 3, 65, 0x40d, (0, 0, DATA, DATA+64)),
            ("lmp_master_pair", 0x1E2848A, 5, 66, 0x42b, (0, 0, DATA, DATA+64))):
        pair, _ = connected(elf, app, DecoderPort)
        full = pair.call("lmp_malloc", 0x1E1CD82, 12216, result=True, budget=50000)
        require(full, "Fill the RX pool")
        for cpu in pair.both:
            cpu.write(FIRST+40, "BB", stage, step)
            cpu.write(DATA+64, "I", command)
        check(pair, name, address, FIRST, *args)
    return counts, covered
