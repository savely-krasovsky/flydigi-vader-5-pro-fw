"""Host-facing LE traffic through the registered link-layer worker."""

from pathlib import Path
from struct import pack

from controller_start import GROUP, initial_workers
from diff_le import LePair, LAYER, RADIOS, SLOTS, PAYLOAD, radio_pair
from diff_le_adv import PEER, prepare_advertising
from diff_le_link import connect_request, start_advertising
from diff_le_packet import FEATURES, INFO, RadioRecords, reply
from diff_le_rx import descriptor, enable_rx, interrupt, receive_buffer
from machine import require

WORKER = LAYER+8
DEFAULTS = 0x4DFC


def worker_pointers(cpu, relocated):
    def target(name, original):
        return cpu.symbols[name] if relocated else original

    callbacks = initial_workers(cpu)
    require(cpu.load(target("le_worker_name", 0x1E148E7), 11) == b"link_layer\0", "LE worker name")
    advertising = target("advertiser_callbacks", 0x1E1A8F0)
    connected = target("le_link_callbacks", 0x1E1A898)
    power = target("le_power_ops", 0x1E1850C)
    sleep_name = target("le_sleep_name", 0x1E16407)
    require(cpu.read(advertising, "3I") == (target("le_adv_received", 0x1E1BDAA), 0, 0),
            "LE advertising callbacks")
    require(cpu.read(connected, "3I") == (target("le_link_received", 0x1E1AAD2),
                                            target("le_link_sent", 0x1E1AB6C),
                                            target("le_link_event", 0x1E1AB96)),
            "LE connection callbacks")
    require(cpu.load(sleep_name, 4) == b"ble\0", "LE power name")
    require(cpu.read(power, "9I") ==
            (sleep_name, target("le_sleep_timeout", 0x1E19406),
             target("le_sleep_prepare", 0x1E194B8), target("le_sleep_suspend", 0x1E194E8),
             target("le_sleep_resume", 0x1E19584), target("le_sleep_finish", 0x1E196FE), 0, 0, 0),
            "LE power operations")

    # The fixture uses one slot. The three heap fields are physical
    # addresses of PowerClient.ops, EventAction.action and ReceiveAction.action.
    # Keep comparing them after removal, until the allocator reuses the bytes.
    return {
        **{GROUP+8+4*i: (entry,) for i, entry in enumerate(callbacks)},
        WORKER+16: (target("le_process", 0x1E1B290),),
        RADIOS+476: (advertising, connected),
        0x2FC18+12: (power,),
        0x2FB68+8: (target("le_connection_failed", 0x1E1AACE),),
        0x2FD4C+8: (target("le_narrow_window", 0x1E1AA64),),
        0x6E18+8: (target("le_supervision_expired", 0x1E1AC18),),
    }


class LinkLayerPair(LePair):
    def __init__(self, elf, app, windows, model):
        super().__init__(elf, app, windows, model)
        self.relocated = Path(elf).name == "application.elf"
        original = worker_pointers(self.factory, False)
        linked = worker_pointers(self.rebuilt, self.relocated)
        self.targets = {address: dict(zip(values, linked[address], strict=True))
                        for address, values in original.items()}

    def snapshot(self, cpu, start, size):
        # Leave both reference-layout builds byte-for-byte. An independent
        # link may move a known target only at its own pointer field.
        data = super().snapshot(cpu, start, size)
        if not self.relocated or cpu is self.factory:
            return data
        for address, targets in self.targets.items():
            offset = address - start
            if not 0 <= offset <= size-4:
                continue
            old, = self.factory.read(address, "I")
            if old in targets:
                require(cpu.read(address, "I") == (targets[old],),
                        f"LE worker pointer at {address:#x}")
                data = data[:offset] + pack("<I", old) + data[offset+4:]
        return data


def start(elf, app):
    pair = prepare_advertising(radio_pair(elf, app, RadioRecords, pair_type=LinkLayerPair))
    pair.windows += ((GROUP, 184), (LAYER, 556), (0xE574, 4))
    for cpu in pair.both:
        cpu.write(GROUP, "II", GROUP, GROUP)
        cpu.write(0x4D5F, "BB", 0x20, 9)
        cpu.write(0x4D68, "H", 0x1234)
        cpu.write(INFO, "B", 127)
        cpu.write(DEFAULTS, "HH", 0, 0)
    pair.call("le_start", 0x1E1BF1A, budget=50000)
    require(pair.factory.read(LAYER, "II") == (LAYER+44, LAYER+44), "LE event memory")
    require(pair.factory.read(WORKER+8, "III") == (GROUP, 0x1E148E7, 0x1E1B290), "LE worker")
    require(pair.factory.read(DEFAULTS+4, "HH") == (251, 2120), "Initial data length")
    require(pair.factory.load(INFO+34, 8) == FEATURES, "Local LE features")
    require(pair.factory.read(INFO+50, "BxH") == (9, 0x1234), "Shared version")
    require(pair.factory.read(INFO+64, "BxH") == (8, 27), "LE ACL capacity")
    return pair


def run(pair, ready=False):
    pair.call("workers_run", 0x1E0EE76, GROUP, budget=60000)
    require(pair.factory.read(WORKER+21, "BB") == (ready, 0), "LE work remaining")
    require(pair.factory.events == pair.rebuilt.events, "HCI forwarding")
    return pair.factory.events.copy()


def connect(pair):
    enable_rx(pair)
    start_advertising(pair, 0)
    for cpu in pair.both:
        cpu.write(RADIOS+16, "H", 0)
        packet = receive_buffer(cpu, 1)
        descriptor(cpu, 1, 1, 0x45, 34 << 8)
        connect_request(cpu, packet, 1, PEER, 5)
    interrupt(pair)
    link, = pair.factory.read(RADIOS+472, "I")
    require(not run(pair, True), "Connection completion must wait for the next pass")
    require(pair.factory.read(link+112, "H") == (0x50,), "First LE handle")
    events = run(pair)
    require(len(events) == 1 and events[0][1][:6] == bytes.fromhex("3e1301005000"),
            f"Connection event {events}")
    return link


def frame(pair, llid, data, bank=0):
    for cpu in pair.both:
        cpu.write(RADIOS+16, "H", bank)
        cpu.write(RADIOS+102+bank, "B", 1)
        packet = receive_buffer(cpu, bank)
        descriptor(cpu, bank, 0x101, 0, (len(data) << 8) | llid)
        cpu.store(packet+25, data)
    interrupt(pair)
    return packet


def compare(elf, app):
    pair = start(elf, app)
    require(not run(pair), "Empty link layer")
    link = connect(pair)
    packet = frame(pair, 2, b"abcd")
    events = run(pair)
    require(events == [(2, bytes.fromhex("50200400")+b"abcd")], f"ACL from IRQ {events}")
    pair.call("le_release_acl", 0x1E1A880, packet+21)
    frame(pair, 3, b"\x08"+bytes(range(8)), 1)
    require(not run(pair), "Feature request should reply over the air")
    reply(pair, b"\x09"+FEATURES)
    require(pair.factory.read(link+52, "B") == (7,), "Active peripheral")
    frame(pair, 3, b"\x02\x13")
    events = run(pair)
    require(events == [(4, bytes.fromhex("050400500013")), (4, bytes.fromhex("fe020000"))],
            f"Link release {events}")
    require(pair.factory.read(SLOTS, "I") == (0,), "Radio slot retained")
    require(pair.factory.read(LAYER+32, "HB") == (0, 254), "Released registry")
    return pair.results()


def compare_tx(elf, app):
    pair = start(elf, app)
    link = connect(pair)
    pair.windows += ((link, 304),)
    for cpu in pair.both:
        cpu.write(RADIOS+100, "BB", 1, 1)
    # Two host writes occupy four radio fragments at the initial 27-byte limit.
    for size in (62, 9):
        for cpu in pair.both:
            cpu.store(PAYLOAD, pack("<HH", 0x2050, size) + bytes(range(size)))
        pair.call("controller_receive", 0x1E181D8, 2, PAYLOAD, size+4, budget=30000)
    for expected in ((27, 27), (8, 9)):
        packets = pair.factory.read(RADIOS+384, "II")
        sizes = tuple(pair.factory.read(packet+14, "B")[0] for packet in packets)
        require(sizes == expected, f"LL fragments {sizes}")
        for cpu in pair.both:
            cpu.write(RADIOS+100, "BB", 1, 1)
        interrupt(pair)
        require(pair.factory.read(link+116, "I") == (2,), "Two TX acknowledgements")
        events = run(pair)
        if expected[0] == 27:
            require(not events, "Partial packet acknowledged as a full packet")
        else:
            require(events == [(4, bytes.fromhex("13050150000200"))], "HCI completion count")
    require(pair.factory.read(link+124, "II") == (link+124, link+124), "ACL transfer leaked")
    frame(pair, 3, pack("<B4H", 20, 99, 1000, 88, 990))
    require(not run(pair, True), "Queued length event")
    require(run(pair) == [(4, bytes.fromhex("3e0b0750006300e8035800de03"))], "Length negotiated")
    interrupt(pair)
    for cpu in pair.both:
        cpu.write(RADIOS+100, "BB", 1, 1)
    interrupt(pair)
    require(pair.factory.read(link+120, "I") == (1,), "Control TX acknowledgement")
    require(not run(pair) and pair.factory.read(link+120, "I") == (0,), "Control ACK accounting")
    check_worker_pass(pair, link)
    return pair.results()


def check_worker_pass(pair, link):
    # Inject a second, advertising slot and observe both LE_RX_EMPTY results
    # at the controller boundary. The worker checks the advertiser first.
    context, sender = PAYLOAD+512, PAYLOAD+608
    advertiser, radio = SLOTS+28, RADIOS+596
    advance, deferred, boundary = 0x1DF8400, 0x1DF8440, 0x1DF8480
    empty = {}
    for cpu in pair.both:
        def deliver(source, receiver, *_, machine=cpu):
            machine.events.append(("rx", source, receiver))

        def control(slot, command, result, _, machine=cpu):
            require(command == 19, "Expected LE_RX_EMPTY")
            machine.events.append(("empty", slot, machine.call_stack-result))
            machine.write(result, "I", empty[slot])

        def update(owner, *_, machine=cpu):
            machine.events.append(("advance", owner))
            machine.write(owner+56, "H", 0)

        cpu.hook(cpu.symbols.get("le_rx_deliver", 0x1E19E34), deliver)
        cpu.hook(cpu.symbols.get("le_control", 0x1E19960), control)
        cpu.hook(advance, update)
        cpu.hook(deferred, lambda owner, *_, m=cpu: m.events.append(("deferred", owner)))
        cpu.hook(boundary, lambda owner, *_, m=cpu: m.events.append(("boundary", owner)))
        cpu.write(0x4DF8, "I", context)
        cpu.write(context, "II", 1, sender)
        cpu.write(sender, "I", advertiser)
        cpu.write(advertiser, "I", radio)
        cpu.write(link+56, "H", 0xFFFF)

    # The first callback advances the live counter. The current pass must
    # still evaluate all three instants against its original 0xffff snapshot.
    for handler, instant in ((advance, 0xFFFF), (deferred, 0), (boundary, 0x7FFE)):
        pair.call("le_after_event", 0x1E1AC70, link, handler, instant)
    for adv, data, actions in ((0, 1, ["advance", "boundary"]), (1, 0, ["deferred"]),
                               (2, 3, []), (3, 1, [])):
        empty.update({advertiser: adv, SLOTS: data})
        for cpu in pair.both:
            cpu.write(WORKER+21, "BB", 1, 9)
        pair.call("le_process", 0x1E1B290, WORKER, budget=12000)
        for cpu in pair.both:
            moved = pair.relocated and cpu is pair.rebuilt
            peripheral = cpu.symbols["le_peripheral_connected"] if moved else 0x1E1BA66
            packet = cpu.symbols["le_packet"] if moved else 0x1E1B55A
            expected = [("rx", radio, peripheral), ("empty", advertiser, 56),
                        ("rx", RADIOS, packet), *((action, link) for action in actions),
                        ("empty", SLOTS, 60)]
            require(cpu.events == expected, f"LE worker delivery order {cpu.events}")
            state = (0, 0) if adv & data & 1 else (1, 9)
            require(cpu.read(WORKER+21, "BB") == state, "LE worker idle decision")


def check_pool_shutdown(pair):
    """Shutdown must see both pools before clearing either of them."""
    from diff_le import EXCHANGE, RX_POOL, TX_POOL

    pools = 0x7310+420
    for cpu in pair.both:
        def clear(pool, *_, machine=cpu):
            require(machine.regs[-28] == 1, "LE disabled before clearing the DMA pools")
            machine.events.append(pool)
            if pool == TX_POOL:
                # The second call must fetch the receiver again.
                machine.write(pools, "I", PAYLOAD)

        cpu.hook(cpu.symbols.get("packet_pool_clear", 0x1E0EF0C), clear)
    for rx, tx in ((0, 0), (0, TX_POOL), (RX_POOL, 0), (RX_POOL, TX_POOL)):
        for cpu in pair.both:
            cpu.write(pools, "II", rx, tx)
            cpu.regs[-28] = 1
        pair.call("le_radio_stop", 0x1E1A834)
        for cpu in pair.both:
            expected = [tx, PAYLOAD] if rx and tx else []
            require(cpu.events == expected, "LE shutdown pool order")
            require(cpu.regs[-28] == 0, "LE left enabled after shutdown")

    # Slot zero belongs to the primary radio. Closing a secondary slot
    # can change both pool pointers before the driver's final cleanup.
    for cpu in pair.both:
        def close(slot, *_, machine=cpu):
            require(machine.regs[-28] == 1, "LE disabled before closing secondary slot")
            machine.events.append(slot)
            machine.write(pools, "II", RX_POOL, TX_POOL)

        cpu.hook(cpu.symbols.get("le_slot_close", 0x1E19FE8), close)
    for primary, secondary in ((1, 0), (0, 1), (0xFFFF, 0x8000)):
        for cpu in pair.both:
            cpu.write(EXCHANGE, "HH", primary, secondary)
            cpu.write(pools, "II", 0, 0)
            cpu.regs[-28] = 1
        pair.call("le_radio_stop", 0x1E1A834)
        expected = [SLOTS+28, TX_POOL, PAYLOAD] if secondary else []
        for cpu in pair.both:
            require(cpu.events == expected, "LE secondary shutdown order")
            require(cpu.regs[-28] == 0, "LE left enabled after closing slots")


def compare_reset(elf, app):
    pair = start(elf, app)
    for size, time in ((27, 328), (251, 2120), (252, 2121), (65535, 65535),
                       (0, 328), (64, 0), (0, 0)):
        if size == 27:
            start_advertising(pair, 0)
        if size == 251:
            connect(pair)
        active = pair.factory.read(DEFAULTS+4, "HH")
        for cpu in pair.both:
            cpu.write(PAYLOAD, "HH", size, time)
        pair.call("le_write_default_length", 0x1E1C4E6, PAYLOAD)
        require(pair.factory.read(DEFAULTS, "4H") == (size, time, *active),
                "HCI write changed active data length")
        pair.call("le_reset", 0x1E1C3AA, budget=60000)
        require(pair.factory.read(DEFAULTS+4, "HH") ==
                (min(size or 251, 251), min(time or 2120, 2120)), "Length clamp")
        require(pair.factory.read(GROUP, "II") == (WORKER, WORKER), "Worker registration")
        require(pair.factory.read(WORKER, "II") == (GROUP, GROUP), "Duplicate worker")
        require(pair.factory.read(LAYER+36, "II") == (LAYER+36, LAYER+36), "Reset retained links")
        require(not run(pair), "Stale event after reset")
    for index in range(2):
        slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        require(slot == SLOTS + 28*index, "Radio allocation order")
    pair.call("le_radio_stop", 0x1E1A834, budget=30000)
    require(pair.factory.read(SLOTS, "I") == (RADIOS,), "Radio stop altered the primary slot")
    require(pair.factory.read(SLOTS+28, "I") == (0,), "Radio stop retained the secondary slot")
    pair.call("le_slot_close", 0x1E19FE8, SLOTS, budget=30000)
    check_pool_shutdown(pair)
    return pair.results()


def compare_messages(elf, app):
    from diff_ccm import PORT
    from diff_le_adv import LOCAL
    from diff_le_packet import RANDOM

    pair = start(elf, app)
    for cpu in pair.both:
        cpu.store(0x7588, LOCAL)
        cpu.store(INFO+8, bytes(6))
        cpu.regs[RANDOM] = 0xA5
        cpu.regs.update({PORT+offset: offset for offset in range(0, 28, 4)})
    pair.call("le_set_public_address", 0x1E1C524)
    require(pair.factory.load(INFO+8, 6) == LOCAL, "Board LE address")
    pair.call("le_wake", 0x1E1BDA0)

    def message(opcode, args=b"", response=None):
        for cpu in pair.both:
            cpu.write(PAYLOAD, "I", opcode)
            cpu.store(PAYLOAD+4, args)
        pair.call("le_message", 0x1E1C536, PAYLOAD, budget=50000)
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
        moved = pair.relocated and cpu is pair.rebuilt
        name = cpu.symbols["controller_name"] if moved else 0x1E1645E
        require(cpu.load(name, 9) == b"btctrler\0", "Controller task name")
        cpu.call(cpu.symbols.get("task_launch", 0x1E29986), 0x1DF0000, name, budget=30000)
    pair.check("task_launch")
    # The hold wrapper always posts a full 16-bit count. Only dispatch
    # the last message, which names the live link established above.
    for value in (0, 0x100, 0xfff, 0x1000, 0xffff, 0x50):
        pair.call("le_hold_connection", 0x1E1C90E, value)
        pair.call("task_wait", 0x2646, PAYLOAD, result=True, budget=10000)
        for cpu in pair.both:
            require(cpu.read(PAYLOAD, "4I") == (0x400006, 0xF884, value, 65535), "Hold message")
    pair.call("le_message", 0x1E1C536, PAYLOAD+4)
    require(pair.factory.read(RADIOS+346, "H") == (65535,), "Hold duration")
    require(pair.factory.events == pair.rebuilt.events == [(4, bytes.fromhex("0f04000184f8"))],
            "Hold status")
    pair.call("le_close", 0x1E1B26C, link, budget=30000)

    # Observe the packed command at the link boundary, including its size
    # and position in the mailbox frame. A rejection has no key payload.
    key = bytes(range(16))
    changed = 0xC923
    sizes = {0x0406: 3, 0x201A: 18, 0x201B: 2, 0xF883: 3, 0xF884: 4}
    for cpu in pair.both:
        def control(opcode, parameters, *_, machine=cpu):
            size = sizes[opcode]
            machine.events.append((opcode, machine.call_stack-parameters,
                                   machine.load(parameters, size+1)))
            # Completions reload the handle from the packed reply.
            machine.write(parameters, "H", changed)
            return 2

        cpu.hook(cpu.symbols.get("le_link_control", 0x1E1C02C), control)

    for opcode, distance, body in ((0x0406, 24, b"\x13"), (0x201A, 180, key),
                                   (0x201B, 184, b""), (0xF883, 188, b"\x13"),
                                   (0xF884, 192, b"\x13\x34")):
        args = pack("<I", handle) + (key if opcode == 0x201A else pack("<I", 0x56783413))
        for cpu in pair.both:
            cpu.store(cpu.call_stack-196, b"\xA5"*176)
            cpu.store(PAYLOAD, pack("<I", opcode)+args)
        pair.call("le_message", 0x1E1C536, PAYLOAD, budget=50000)
        if opcode in (0x201A, 0x201B):
            response = pack("<BBBHBH", 14, 6, 1, opcode, 2, changed & 0xFFF)
        else:
            response = pack("<BBBBH", 15, 4, 2, 1, opcode)
        expected = [(opcode, distance, pack("<H", handle)+body+b"\xA5"), (4, response)]
        require(pair.factory.events == pair.rebuilt.events == expected,
                f"Packed LE control {opcode:#x} {pair.factory.events} {pair.rebuilt.events}")

    # Three advertising commands stage independent copies of the inline
    # bytes. Mutating the copy must leave the queue entry untouched.
    for opcode, name, target, size, distance in (
            (0x2006, "le_adv_parameters", 0x1E1C23E, 15, 39),
            (0x2008, "le_adv_data", 0x1E1C266, 32, 71),
            (0x2009, "le_scan_response", 0x1E1C2A6, 32, 103)):
        payload = bytes(range(size))
        for cpu in pair.both:
            def receive(parameters, *_, machine=cpu):
                machine.events.append((machine.call_stack-parameters,
                                       machine.load(parameters, size+1)))
                machine.store(parameters, bytes(size))
                return 0

            cpu.hook(cpu.symbols.get(name, target), receive)
            cpu.store(cpu.call_stack-196, b"\xA5"*176)
            cpu.store(PAYLOAD, pack("<I", opcode)+payload)
        pair.call("le_message", 0x1E1C536, PAYLOAD)
        for cpu in pair.both:
            require(cpu.events == [(distance, payload+b"\xA5")], f"Mailbox snapshot {name}")
            require(cpu.load(PAYLOAD+4, size) == payload, f"Mailbox data ownership {name}")
    return pair.results()


if __name__ == "__main__":
    import sys
    from machine import reference

    image, factory = sys.argv[1], reference(sys.argv[2])
    total = 0
    for check in (compare, compare_tx, compare_reset, compare_messages):
        calls, _ = check(image, factory)
        total += sum(calls.values())
    print(f"LE worker dispatch and mailbox matched {total} calls")
