"""Host-facing LE traffic through the registered link-layer worker."""

from struct import pack

from addresses import at, field, size
from board import controller
from controller_start import GROUP
from le_callbacks import LinkLayerPair
from machine import require
from test_diff_ccm import PORT
from test_diff_le import (EVENTS, EXCHANGE, LAYER, PAYLOAD, RADIOS, RX_POOL, SECOND_RADIO,
                          SECOND_SLOT, SLOTS, TX_POOL, le_radio, radio_pair, variables)
from test_diff_le_adv import LOCAL, PEER, prepare_advertising
from test_diff_le_link import connect_request, start_advertising
from test_diff_le_packet import FEATURES, INFO, RANDOM, RadioRecords, reply
from test_diff_le_rx import RX_IRQ, descriptor, enable_rx, interrupt, receive_buffer

WORKER = at("le_layer", "worker")
DEFAULTS, INITIAL = at("le_suggested_tx_octets"), at("le_initial_tx_octets")
WORKER_READY = at("le_layer", "worker.ready")


def start(elf, app):
    pair = prepare_advertising(radio_pair(elf, app, RadioRecords, pair_type=LinkLayerPair))
    pair.windows += variables("controller_workers", "hci_info", "le_layer", "le_event_memory",
                              "controller_pending")
    for cpu in pair.both:
        cpu.write(GROUP, "II", GROUP, GROUP)
        cpu.write(at("hci_info", "event_mask[7]"), "BB", 0x20, 9)
        cpu.write(at("hci_info", "manufacturer"), "H", 0x1234)
        cpu.write(INFO, "B", 127)
        cpu.write(DEFAULTS, "HH", 0, 0)
    pair.call("le_start", budget=50000)
    require(pair.factory.read(LAYER, "II") == (EVENTS, EVENTS), "LE event memory")
    require(pair.factory.read(at("le_layer", "worker.group"), "III") ==
            (GROUP, at("le_worker_name"), at("le_process")), "LE worker")
    require(pair.factory.read(INITIAL, "HH") == (251, 2120), "Initial data length")
    require(pair.factory.load(at("le_info", "features"), 8) == FEATURES, "Local LE features")
    require(pair.factory.read(at("le_info", "version"), "BxH") == (9, 0x1234), "Shared version")
    require(pair.factory.read(at("le_info", "acl_packets"), "BxH") == (8, 27), "LE ACL capacity")
    return pair


def run(pair, ready=False):
    pair.call("workers_run", GROUP, budget=60000)
    require(pair.factory.read(WORKER_READY, "BB") == (ready, 0), "LE work remaining")
    require(pair.factory.events == pair.rebuilt.events, "HCI forwarding")
    return pair.factory.events.copy()


def connect(pair):
    enable_rx(pair)
    start_advertising(pair, 0)
    for cpu in pair.both:
        cpu.write(le_radio("frame.rx_toggle"), "H", 0)
        packet = receive_buffer(cpu, 1)
        descriptor(cpu, 1, 1, 0x45, 34 << 8)
        connect_request(cpu, packet, 1, PEER, 5)
    interrupt(pair)
    link = pair.read_pointer(le_radio("context"))
    require(not run(pair, True), "Connection completion must wait for the next pass")
    require(pair.factory.read(link + field("LeLink.handle"), "H") == (0x50,), "First LE handle")
    events = run(pair)
    require(len(events) == 1 and events[0][1][:6] == bytes.fromhex("3e1301005000"),
            f"Connection event {events}")
    return link


def prepare_frame(pair, llid, data, bank):
    for cpu in pair.both:
        cpu.write(le_radio("frame.rx_toggle"), "H", bank)
        cpu.write(le_radio(f"frame.rx{bank}_control"), "B", 1)
        packet = receive_buffer(cpu, bank)
        descriptor(cpu, bank, 0x101, 0, (len(data) << 8) | llid)
        cpu.store(packet + field("LeReceive.payload"), data)
    return packet


def frame(pair, llid, data, bank=0):
    packet = prepare_frame(pair, llid, data, bank)
    interrupt(pair)
    return packet


def test_le_worker(elf, app):
    pair = start(elf, app)
    require(not run(pair), "Empty link layer")
    link = connect(pair)
    packet = frame(pair, 2, b"abcd")
    events = run(pair)
    require(events == [(2, bytes.fromhex("50200400")+b"abcd")], f"ACL from IRQ {events}")
    pair.call("le_release_acl", packet + field("LeReceive.acl_header"))
    frame(pair, 3, b"\x08"+bytes(range(8)), 1)
    require(not run(pair), "Feature request should reply over the air")
    reply(pair, b"\x09"+FEATURES)
    require(pair.factory.read(link + field("LeLink.state"), "B") == (7,), "Active peripheral")
    frame(pair, 3, b"\x02\x13")
    events = run(pair)
    require(events == [(4, bytes.fromhex("050400500013")), (4, bytes.fromhex("fe020000"))],
            f"Link release {events}")
    require(pair.factory.read(SLOTS, "I") == (0,), "Radio slot retained")
    require(pair.factory.read(at("le_layer", "handles"), "HB") == (0, 254), "Released registry")
    return pair.results()


def test_rx_during_wait(elf, app):
    from test_diff_hci import launch_hci_task

    pair = start(elf, app)
    connect(pair)
    launch_hci_task(pair, controller=True)

    def receive_wake():
        require(pair.call("task_wait", PAYLOAD, result=True) == 13 and
                pair.factory.read(PAYLOAD, "I") == (0xff,), "Controller wake message")

    pair.call("worker_wake", WORKER)
    receive_wake()
    prepare_frame(pair, 2, b"abcd", 0)
    for cpu in pair.both:
        # The interrupted worker and the IRQ need separate stacks.
        cpu.cpu.set_reg("ssp", cpu.call_stack - 128)

        def before_wait(*_, machine=cpu):
            # RETI returns to the same entry, with the worker ready again.
            if machine.read(WORKER_READY, "B") == (0,):
                machine.cpu.irq_line(RX_IRQ, 1)

        cpu.observe_call("controller_wait", before_wait)
        cpu.observe_call("le_rx_irq", lambda *_, core=cpu.cpu: core.irq_line(RX_IRQ, 0))

    # The factory clears pending after this IRQ even though an ACL is waiting.
    require(not run(pair, True), "RX arrived after the last worker pass")
    receive_wake()
    require(pair.factory.read(at("controller_pending"), "B") == (0,), "Wait cleared pending")
    return pair.results()


def test_tx(elf, app):
    pair = start(elf, app)
    link = connect(pair)
    pair.windows += ((link, size("LeLink")),)
    for cpu in pair.both:
        cpu.write(le_radio("frame.tx0_control"), "BB", 1, 1)
    # Two host writes occupy four radio fragments at the initial 27-byte limit.
    for length in (62, 9):
        for cpu in pair.both:
            cpu.store(PAYLOAD, pack("<HH", 0x2050, length) + bytes(range(length)))
        pair.call("controller_receive", 2, PAYLOAD, length+4, budget=30000)
    for expected in ((27, 27), (8, 9)):
        packets = pair.factory.read(le_radio("tx"), "II")
        sizes = tuple(pair.factory.read(packet + field("LePacket.length"), "B")[0]
                      for packet in packets)
        require(sizes == expected, f"LL fragments {sizes}")
        for cpu in pair.both:
            cpu.write(le_radio("frame.tx0_control"), "BB", 1, 1)
        interrupt(pair)
        require(pair.factory.read(link + field("LeLink.sent_data"), "I") == (2,),
                "Two TX acknowledgements")
        events = run(pair)
        if expected[0] == 27:
            require(not events, "Partial packet acknowledged as a full packet")
        else:
            require(events == [(4, bytes.fromhex("13050150000200"))], "HCI completion count")
    outstanding = link + field("LeLink.outstanding")
    require(pair.factory.read(outstanding, "II") == (outstanding, outstanding),
            "ACL transfer leaked")
    frame(pair, 3, pack("<B4H", 20, 99, 1000, 88, 990))
    require(not run(pair, True), "Queued length event")
    require(run(pair) == [(4, bytes.fromhex("3e0b0750006300e8035800de03"))], "Length negotiated")
    interrupt(pair)
    for cpu in pair.both:
        cpu.write(le_radio("frame.tx0_control"), "BB", 1, 1)
    interrupt(pair)
    require(pair.factory.read(link + field("LeLink.sent_control"), "I") == (1,),
            "Control TX acknowledgement")
    require(not run(pair) and pair.factory.read(link + field("LeLink.sent_control"), "I") == (0,),
            "Control ACK accounting")
    check_worker_pass(pair, link)
    return pair.results()


def check_worker_pass(pair, link):
    # Inject a second, advertising slot and observe both LE_RX_EMPTY results
    # at the controller boundary. The worker checks the advertiser first.
    context, sender = PAYLOAD+512, PAYLOAD+608
    advertiser, radio = SECOND_SLOT, SECOND_RADIO
    advance, deferred, boundary = 0x1DF8400, 0x1DF8440, 0x1DF8480
    empty = {}
    for cpu in pair.both:
        def deliver(source, receiver, *_, machine=cpu):
            machine.events.append(("rx", machine.origin(source), receiver))

        def control(slot, command, result, _, machine=cpu):
            require(command == 19, "Expected LE_RX_EMPTY")
            machine.events.append(("empty", machine.origin(slot), machine.call_stack-result))
            machine.write(result, "I", empty[machine.origin(slot)])

        def update(owner, *_, machine=cpu):
            machine.events.append(("advance", owner))
            machine.write(owner + field("LeLink.event_count"), "H", 0)

        cpu.hook("le_rx_deliver", deliver)
        cpu.hook("le_control", control)
        cpu.hook(advance, update)
        cpu.hook(deferred, lambda owner, *_, m=cpu: m.events.append(("deferred", owner)))
        cpu.hook(boundary, lambda owner, *_, m=cpu: m.events.append(("boundary", owner)))
        cpu.write(at("advertising"), "I", context)
        cpu.write(context, "II", 1, sender)
        cpu.write(sender, "I", advertiser)
        cpu.write(advertiser, "I", radio)
        cpu.write(link + field("LeLink.event_count"), "H", 0xFFFF)

    # The first callback advances the live counter. The current pass must
    # still evaluate all three instants against its original 0xffff snapshot.
    for handler, instant in ((advance, 0xFFFF), (deferred, 0), (boundary, 0x7FFE)):
        pair.call("le_after_event", link, handler, instant)
    for adv, data, actions in ((0, 1, ["advance", "boundary"]), (1, 0, ["deferred"]),
                               (2, 3, []), (3, 1, [])):
        empty.update({advertiser: adv, SLOTS: data})
        for cpu in pair.both:
            cpu.write(WORKER_READY, "BB", 1, 9)
        pair.call("le_process", WORKER, budget=12000)
        for cpu in pair.both:
            expected = [("rx", radio, cpu.at("le_peripheral_connected")), ("empty", advertiser, 56),
                        ("rx", RADIOS, cpu.at("le_packet")),
                        *((action, link) for action in actions),
                        ("empty", SLOTS, 60)]
            require(cpu.events == expected, f"LE worker delivery order {cpu.events}")
            state = (0, 0) if adv & data & 1 else (1, 9)
            require(cpu.read(WORKER_READY, "BB") == state, "LE worker idle decision")


def check_pool_shutdown(pair):
    """Shutdown must see both pools before clearing either of them."""
    # The second pointer, le_tx, follows the first.
    pools = controller("le_rx")
    for cpu in pair.both:
        def clear(pool, *_, machine=cpu):
            require(machine.regs[-28] == 1, "LE disabled before clearing the DMA pools")
            machine.events.append(machine.origin(pool))
            if pool == machine.at(TX_POOL):
                # The second call must fetch the receiver again.
                machine.write(pools, "I", PAYLOAD)

        cpu.hook("packet_pool_clear", clear)
    for rx, tx in ((0, 0), (0, TX_POOL), (RX_POOL, 0), (RX_POOL, TX_POOL)):
        for cpu in pair.both:
            cpu.write(pools, "II", rx, tx)
            cpu.regs[-28] = 1
        pair.call("le_radio_stop")
        for cpu in pair.both:
            expected = [tx, PAYLOAD] if rx and tx else []
            require(cpu.events == expected, "LE shutdown pool order")
            require(cpu.regs[-28] == 0, "LE left enabled after shutdown")

    # Slot zero belongs to the primary radio. Closing a secondary slot
    # can change both pool pointers before the driver's final cleanup.
    for cpu in pair.both:
        def close(slot, *_, machine=cpu):
            require(machine.regs[-28] == 1, "LE disabled before closing secondary slot")
            machine.events.append(machine.origin(slot))
            machine.write(pools, "II", RX_POOL, TX_POOL)

        cpu.hook("le_slot_close", close)
    for primary, secondary in ((1, 0), (0, 1), (0xFFFF, 0x8000)):
        for cpu in pair.both:
            cpu.write(EXCHANGE, "HH", primary, secondary)
            cpu.write(pools, "II", 0, 0)
            cpu.regs[-28] = 1
        pair.call("le_radio_stop")
        expected = [SECOND_SLOT, TX_POOL, PAYLOAD] if secondary else []
        for cpu in pair.both:
            require(cpu.events == expected, "LE secondary shutdown order")
            require(cpu.regs[-28] == 0, "LE left enabled after closing slots")


def test_reset(elf, app):
    pair = start(elf, app)
    for octets, time in ((27, 328), (251, 2120), (252, 2121), (65535, 65535),
                       (0, 328), (64, 0), (0, 0)):
        if octets == 27:
            start_advertising(pair, 0)
        if octets == 251:
            connect(pair)
        active = pair.factory.read(INITIAL, "HH")
        for cpu in pair.both:
            cpu.write(PAYLOAD, "HH", octets, time)
        pair.call("le_write_default_length", PAYLOAD)
        require(pair.factory.read(DEFAULTS, "4H") == (octets, time, *active),
                "HCI write changed active data length")
        pair.call("le_reset", budget=60000)
        require(pair.factory.read(INITIAL, "HH") ==
                (min(octets or 251, 251), min(time or 2120, 2120)), "Length clamp")
        require(pair.factory.read(GROUP, "II") == (WORKER, WORKER), "Worker registration")
        require(pair.factory.read(WORKER, "II") == (GROUP, GROUP), "Duplicate worker")
        require(pair.factory.read(at("le_layer", "links"), "II") == (at("le_layer", "links"),)*2,
                "Reset retained links")
        require(not run(pair), "Stale event after reset")
    for index in range(2):
        slot = pair.call("le_slot_open", result=True, budget=20000)
        require(slot == (SLOTS, SECOND_SLOT)[index], "Radio allocation order")
    pair.call("le_radio_stop", budget=30000)
    require(pair.factory.read(SLOTS, "I") == (RADIOS,), "Radio stop altered the primary slot")
    require(pair.factory.read(SECOND_SLOT, "I") == (0,), "Radio stop retained the secondary slot")
    pair.call("le_slot_close", SLOTS, budget=30000)
    check_pool_shutdown(pair)
    return pair.results()


def test_messages(elf, app):
    pair = start(elf, app)
    for cpu in pair.both:
        cpu.store(controller("le_address"), LOCAL)
        cpu.store(at("le_info", "public_address"), bytes(6))
        cpu.regs[RANDOM] = 0xA5
        cpu.regs.update({PORT+offset: offset for offset in range(0, 28, 4)})
    # The factory code finds the address itself.
    pair.call("le_set_public_address", pair.address(controller("le_address")))
    require(pair.factory.load(at("le_info", "public_address"), 6) == LOCAL, "Board LE address")
    pair.call("le_wake")

    def message(opcode, args=b"", response=None):
        for cpu in pair.both:
            cpu.write(PAYLOAD, "I", opcode)
            cpu.store(PAYLOAD+4, args)
        pair.call("le_message", PAYLOAD, budget=50000)
        events = pair.factory.events
        expected = [(4, response)] if response else []
        require(events == pair.rebuilt.events == expected, f"LE mailbox {opcode:#x} {events}")

    for code in (1, 5, 7, *range(11, 23), 28, 0x27, 0x82, 0x85):
        message(0x2000 + code)
    message(0x2006, pack("<HHBBB6sBB", 32, 160, 0, 0, 0, PEER, 7, 0))
    message(0x2008, bytes([31])+bytes(range(31)))
    message(0x2009, bytes([10])+bytes(reversed(range(31))))
    message(0x200A, pack("<I", 1))
    require(pair.factory.read(SLOTS, "I") == (RADIOS,), "Mailbox advertising")
    message(0x200A, pack("<I", 0))
    require(pair.factory.read(SLOTS, "I") == (0,), "Mailbox advertising stopped")
    message(0x2017, bytes(range(32)), bytes.fromhex("0e1401172000")+pack("<4I", 12, 16, 20, 24))
    message(0x2018, response=bytes.fromhex("0e0c01182000")+b"\xa5"*8)
    handle = 0xF142
    for opcode in (0x201A, 0x201B):
        message(opcode, pack("<I", handle)+bytes(16), pack("<BBBHBH", 14, 6, 1, opcode, 2,
                                                       handle & 0xfff))
    for cpu in pair.both:
        cpu.write(PAYLOAD+64, "H", handle)
    for opcode in (0x0406, 0x2019, 0x2025, 0x2026, 0xF883, 0xF884):
        args = (PAYLOAD+64, 0) if opcode == 0x2019 else (handle, 0x13)
        status = 0 if opcode in (0x2025, 0x2026) else 2
        message(opcode, pack("<II", *args), pack("<BBBBH", 15, 4, status, 1, opcode))

    link = connect(pair)
    for cpu in pair.both:
        name = at("controller_name")
        require(cpu.load(name, 9) == b"btctrler\0", "Controller task name")
        cpu.call("task_create", 0x1DF0000, 0, name, budget=30000)
    pair.check("task_create")
    # The hold wrapper always posts a full 16-bit count. Only dispatch
    # the last message, which names the live link established above.
    for value in (0, 0x100, 0xfff, 0x1000, 0xffff, 0x50):
        pair.call("le_hold_connection", value)
        pair.call("task_wait", PAYLOAD, result=True, budget=10000)
        for cpu in pair.both:
            require(cpu.read(PAYLOAD, "4I") == (0x400006, 0xF884, value, 65535), "Hold message")
    pair.call("le_message", PAYLOAD+4)
    require(pair.factory.read(le_radio("hold"), "H") == (65535,), "Hold duration")
    require(pair.factory.events == pair.rebuilt.events == [(4, bytes.fromhex("0f04000184f8"))],
            "Hold status")
    pair.call("le_close", link, budget=30000)

    # Observe the packed command at the link boundary, including its size
    # and position in the mailbox frame. A rejection has no key payload.
    key = bytes(range(16))
    changed = 0xC923
    sizes = {0x0406: 3, 0x201A: 18, 0x201B: 2, 0xF883: 3, 0xF884: 4}
    for cpu in pair.both:
        def control(opcode, parameters, *_, machine=cpu):
            length = sizes[opcode]
            machine.events.append((opcode, machine.call_stack-parameters,
                                   machine.load(parameters, length+1)))
            # Completions reload the handle from the packed reply.
            machine.write(parameters, "H", changed)
            return 2

        cpu.hook("le_link_control", control)

    for opcode, distance, body in ((0x0406, 24, b"\x13"), (0x201A, 180, key),
                                   (0x201B, 184, b""), (0xF883, 188, b"\x13"),
                                   (0xF884, 192, b"\x13\x34")):
        args = pack("<I", handle) + (key if opcode == 0x201A else pack("<I", 0x56783413))
        for cpu in pair.both:
            cpu.store(cpu.call_stack-196, b"\xA5"*176)
            cpu.store(PAYLOAD, pack("<I", opcode)+args)
        pair.call("le_message", PAYLOAD, budget=50000)
        if opcode in (0x201A, 0x201B):
            response = pack("<BBBHBH", 14, 6, 1, opcode, 2, changed & 0xFFF)
        else:
            response = pack("<BBBBH", 15, 4, 2, 1, opcode)
        expected = [(opcode, distance, pack("<H", handle)+body+b"\xA5"), (4, response)]
        require(pair.factory.events == pair.rebuilt.events == expected,
                f"Packed LE control {opcode:#x} {pair.factory.events} {pair.rebuilt.events}")

    # Three advertising commands stage independent copies of the inline
    # bytes. Mutating the copy must leave the queue entry untouched.
    for opcode, name, length, distance in ((0x2006, "le_adv_parameters", 15, 39),
                                           (0x2008, "le_adv_data", 32, 71),
                                           (0x2009, "le_scan_response", 32, 103)):
        payload = bytes(range(length))
        for cpu in pair.both:
            def receive(parameters, *_, machine=cpu):
                machine.events.append((machine.call_stack-parameters,
                                       machine.load(parameters, length+1)))
                machine.store(parameters, bytes(length))
                return 0

            cpu.hook(name, receive)
            cpu.store(cpu.call_stack-196, b"\xA5"*176)
            cpu.store(PAYLOAD, pack("<I", opcode)+payload)
        pair.call("le_message", PAYLOAD)
        for cpu in pair.both:
            require(cpu.events == [(distance, payload+b"\xA5")], f"Mailbox snapshot {name}")
            require(cpu.load(PAYLOAD+4, length) == payload, f"Mailbox data ownership {name}")
    return pair.results()
