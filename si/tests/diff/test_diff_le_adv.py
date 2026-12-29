"""Build advertising PDUs in the actual two-bank radio packet pools."""

import itertools
from struct import pack

from addresses import at, field
from context import JIFFIES
from le_callbacks import LinkLayerPair
from machine import require
from test_diff_le import (EVENTS, EXCHANGE, PAYLOAD, RADIOS, SLOTS, LePort, le_radio, slot_pair,
                          variables)
from timers import MESSAGE, NAME, NORMAL, READY, TIMER_RAM, TaskTimers, timers

LOCAL = b"local!"
PEER = b"remote"
ADVERT = bytes(range(31))
SCAN = ADVERT[::-1]
CONTEXT = at("advertising")
TRANSPORT, CAPTURE = 0x18300, 0x1DF8400


def test_le_adv(elf, app):
    pair = slot_pair(elf, app)
    pair.windows += ((PAYLOAD, 256),)
    schedule, data, scan, packet = PAYLOAD, PAYLOAD+32, PAYLOAD+64, PAYLOAD+128
    addresses = schedule+8
    slot = pair.call("le_slot_open", result=True, budget=20000)
    # Address kinds 2 and 3 carry an identity flag above the random-address
    # bit. Neither that flag nor stale LLID bits may reach the PDU type.
    for kind, local, peer, length in itertools.product((*range(8), 255), range(4), range(4),
                                                       (0, 1, 31)):
        for cpu in pair.both:
            cpu.write(le_radio("local.kind"), "B6sB6s", local, LOCAL, peer, PEER)
            cpu.store(data, ADVERT)
            cpu.store(packet, b"\xff"*64)
        pair.call("le_adv_packet", RADIOS, packet, kind, length, data)
        header, size = pair.factory.read(packet + field("LePacket.header"), "HB")
        if kind in (0, 1, 2, 6):
            body = LOCAL + (PEER if kind == 1 else ADVERT[:length])
            rx_random = peer & 1 if kind == 1 else 1
            expected = 0xFF00 | kind | ((local & 1) << 6) | (rx_random << 7)
            require(header == expected and size == len(body), "PDU header and address flags")
            require(pair.factory.load(packet + field("LePacket.payload"), size) == body,
                    "PDU payload")
        else:
            require(pair.factory.load(packet, 64) == b"\xff"*64, "Unsupported PDU")

    # A free bank still needs service when the packet pool is empty.
    # The hardware must not receive ownership until a later retry succeeds.
    allocated = []
    for _ in range(10):
        address = pair.call("le_rx_alloc", 255, result=True)
        if not address:
            break
        allocated.append(address)
    require(0 < len(allocated) < 10, "Receive pool exhausted")
    for bank in (0, 1):
        for cpu in pair.both:
            cpu.write(le_radio(f"frame.rx{bank}_control"), "B", 0xA1)
            cpu.write(le_radio(f"frame.rx{bank}_pointer"), "H", 0xFFFF)
        require(pair.call("le_rx_refill", RADIOS, bank, result=True) == 1,
                "An unfilled bank remains eligible")
        require(pair.factory.read(le_radio(f"rx[{bank}]"), "I") == (0,), "No receive packet")
        require(pair.factory.read(le_radio(f"frame.rx{bank}_control"), "B") == (0xA1,),
                "Retain software ownership")
        require(pair.factory.read(le_radio(f"frame.rx{bank}_pointer"), "H") == (0xFFFF,),
                "Retain DMA offset")
    for address in reversed(allocated):
        pair.call("le_dma_release", address)

    for bank in (0, 1):
        for expected in (1, 0):
            result = pair.call("le_rx_refill", RADIOS, bank, result=True)
            require(result == expected, "Receive DMA ownership")
        address = pair.read_pointer(le_radio(f"rx[{bank}]"))
        require(pair.factory.read(le_radio(f"frame.rx{bank}_pointer"), "H") ==
                (address + field("LeReceive.payload") - EXCHANGE,), "RX pointer")
    pair.call("le_slot_close", slot, budget=20000)

    for kind, period, channels in itertools.product((0, 1, 2, 6), (6, 10, 11, 160), (1, 5, 7)):
        slot = pair.call("le_slot_open", result=True, budget=20000)
        require(slot == SLOTS, "Slot reuse")
        length = period % 32
        for cpu in pair.both:
            cpu.write(schedule, "HH4B", period, 2, channels.bit_count(), channels, period & 3, kind)
            cpu.write(addresses, "6s6s", LOCAL, PEER)
            cpu.write(data, "B31s", length, ADVERT)
            cpu.write(scan, "B31s", 31-length, SCAN)
            cpu.anchors[0, 8] = 0
        for command, args in ((2, (1, addresses)), (3, (0, addresses+6)), (21, (data,)),
                              (22, (scan,))):
            pair.call("le_control", slot, command, *args)
        status = pair.call("le_adv_start", slot, schedule, result=True, budget=20000)
        require(status == 0, "Advertising started")
        require(pair.factory.anchors[0, 8] == (0xC000 if kind != 2 and period >= 11 else 0),
                "Timeout")
        for bank, address in enumerate(pair.factory.read(le_radio("tx"), "II")):
            header, size = pair.factory.read(address + field("LePacket.header"), "HB")
            payload = PEER if kind == 1 else SCAN[:31-length] if bank else ADVERT[:length]
            require(header == 0x40 | (4 if bank and kind != 1 else kind), "Advertising packet type")
            require(pair.factory.load(address + field("LePacket.payload"), size) == LOCAL + payload,
                    "Advertising buffer")
        pair.call("le_slot_close", slot, budget=20000)

    # Exhaust one pool at a time. The caller still owns the slot and
    # must close it to release any buffers allocated before the failure.
    for tx, length in ((0, 2350), (0, 1890), (1, 4630), (1, 4560)):
        occupied = pair.call("le_dma_alloc", tx, length, result=True)
        require(occupied, "Reservation")
        slot = pair.call("le_slot_open", result=True, budget=20000)
        status = pair.call("le_adv_start", slot, schedule, result=True, budget=20000)
        require(status == 0xFFFFFFFE, "Out of DMA buffers")
        pair.call("le_slot_close", slot, budget=20000)
        pair.call("le_dma_release", occupied)
    return pair.results()


KERNEL_LISTS = ("mailboxes", "ready_lists", "delay_bank_a", "delay_bank_b", "pending_ready",
                "terminated_tasks", "suspended_tasks", "delayed_tasks", "overflow_tasks")
STATE = ("advertising", "le_suggested_tx_octets", "le_suggested_tx_time", "le_initial_tx_octets",
         "le_initial_tx_time", "le_info", "bt_address_text", "le_request_rejected",
         "le_accept_count")


def prepare_advertising(pair):
    pair.windows += (*TIMER_RAM, (READY, 80), *variables(*KERNEL_LISTS, *STATE), (PAYLOAD, 256))
    pair.call("mailbox_init")
    pair.call("semaphore_create", READY, 0)
    for cpu in pair.both:
        cpu.write(NAME, "16s", b"app_core")
        cpu.write(at("le_info", "public_address"), "6s6s", LOCAL, LOCAL[::-1])
        cpu.write(at("hci_transport"), "I", TRANSPORT)
        cpu.write(TRANSPORT + field("HciTransport.write"), "I", CAPTURE)
        cpu.hook(CAPTURE, lambda kind, data, length, _, m=cpu:
                 m.events.append((kind, m.load(data, length))))
    pair.call("task_launch", 0x1DF0700, NAME, budget=30000)
    return pair


def advertising_pair(elf, app, model=LePort):
    return prepare_advertising(slot_pair(elf, app, model, pair_type=LinkLayerPair))


def command(pair, code, body, status=0):
    for cpu in pair.both:
        cpu.store(PAYLOAD, body)
    ok = pair.call("le_command", 0x2000+code, PAYLOAD, len(body),
                   result=True, budget=50000)
    reply = bytes((14, 4, 1, code, 0x20, status))
    require(ok == 1 and pair.factory.events == pair.rebuilt.events == [(4, reply)],
            f"LE {code:#x} complete {pair.factory.events} != {reply}")


def test_commands(elf, app):
    pair = advertising_pair(elf, app)
    # The address kind is stored first. Unknown kinds leave the address
    # bytes untouched, even if the low byte names a supported kind.
    for identity in (*range(6), 255, 256, 0x10003):
        for cpu in pair.both:
            cpu.store(PAYLOAD, b"\xa5" * 8)
        pair.call("le_local_address", PAYLOAD, identity)
        address = (LOCAL, LOCAL[::-1])[identity & 1] if identity < 4 else b"\xa5" * 6
        require(pair.factory.load(PAYLOAD, 8) == bytes([identity & 255]) + address + b"\xa5",
                "LE address selection")
    command(pair, 10, b"\0")
    # Each HCI command can be the first one after a full disable. No
    # parameter command has allocated a context or filled the other record.
    for code, record in ((10, b"\x01"), (8, b"\x1f"+ADVERT), (9, b"\x1f"+SCAN)):
        for cpu in pair.both:
            require(cpu.read(CONTEXT, "I") == (0,), "Stale advertising context")
        command(pair, code, record)
        data = record if code == 8 else bytes(32)
        response = record if code == 9 else bytes(32)
        for cpu in pair.both:
            state, = cpu.read(CONTEXT, "I")
            require(state and cpu.load(state + field("Advertising.parameters"), 79) ==
                    bytes(15)+data+response,
                    f"Initial advertising context for command {code}")
            active, sender = cpu.read(state, "B3xI")
            require(active == (code == 10) and bool(sender) == (code == 10),
                    "Only enable starts an advertiser")
        if code != 10:
            command(pair, 10, b"\x01")
        command(pair, 10, b"\0")
    for kind, address_kind in itertools.product(range(5), range(4)):
        maximum = (60, 160, 161, 1024)[address_kind]
        channels = (1, 2, 5, 7)[address_kind]
        params = pack("<HHBBB6sBB", 32, maximum, kind, address_kind, 0, PEER, channels, 3)
        command(pair, 6, params)
        command(pair, 10, b"\0", 2)
        command(pair, 8, b"\x1f"+ADVERT)
        command(pair, 9, b"\x10"+SCAN)
        command(pair, 10, b"\x01")
        state, = pair.factory.read(CONTEXT, "I")
        active, sender = pair.factory.read(state, "B3xI")
        require(active and pair.factory.read(sender, "I") == (SLOTS,), "Advertising state")
        require(pair.factory.read(le_radio("context"), "II") ==
                (sender, at("advertiser_callbacks")), "Radio callback")
        address = LOCAL[::-1] if address_kind & 1 else LOCAL
        require(pair.factory.read(sender + field("Advertiser.local"), "B6s") ==
                (address_kind, address), "Local identity")
        if kind in (1, 4):
            peer_kind = address_kind if address_kind in (2, 3) else 0
            require(pair.factory.read(sender + field("Advertiser.peer"), "B6s") ==
                    (peer_kind, PEER), "Directed identity")
        require(pair.factory.load(le_radio("adv_data"), 31) == ADVERT,
                "Initial advertising snapshot")
        require(pair.factory.load(le_radio("scan_response"), 16) == SCAN[:16],
                "Initial scan response snapshot")
        period = (maximum, 6, max(160, maximum), maximum, 32)[kind]
        spacing = (2, 2, 2, 1, 3)[kind]
        require(pair.factory.anchors[0, 1] == period, "Advertising interval")
        require(pair.factory.read(le_radio("frame.adv_index"), "H") ==
                (channels.bit_count() << 14 | spacing*625,),
                "Channel count and spacing")
        command(pair, 6, params, 12)
        command(pair, 10, b"\x01", 12)
        command(pair, 8, b"\x01"+ADVERT)
        command(pair, 9, b"\x00"+SCAN)
        require(pair.factory.load(state + field("Advertising.data"), 64) == b"\1"+bytes(63),
                "Cleared advertising data")
        require(pair.factory.read(le_radio("adv_length"), "B") == (1,), "Live advertising data")
        require(pair.factory.read(le_radio("scan_length"), "B") == (0,), "Live scan response")
        if kind == 1:
            timer = list(timers(pair.factory, NORMAL))[-1]
            require(pair.factory.read(timer + field("Timer.callback"), "II") ==
                    (at("le_directed_timeout"), sender), "Directed timeout")
            require(pair.factory.read(timer + field("Timer.interval"), "I") == (1280,),
                    "High duty cycle limit")
        command(pair, 10, b"\0")
        require(pair.factory.read(CONTEXT, "I") == (0,), "Advertising state released")

    # Isolate the reload after freeing the sender. Drop the context in
    # the release hook and observe the two stores before the null check.
    context, sender = PAYLOAD, PAYLOAD+128
    address = sender + field("Advertiser.local.address")
    pair.windows += ((0, 8),)
    for cpu in pair.both:
        def release(pointer, *_, machine=cpu):
            machine.events.append(pointer)
            machine.write(CONTEXT, "I", 0)

        cpu.store(0, b"\xA5"*8)
        cpu.store(sender, bytes(24))
        cpu.write(context, "II", 1, sender)
        cpu.write(CONTEXT, "I", context)
        cpu.hook("le_free", release)
    require(pair.call("le_adv_disable", result=True) == 0, "Lost advertiser context")
    for cpu in pair.both:
        require(cpu.events == [sender], "Advertising context released twice")
        require(cpu.load(0, 8) == bytes(1)+b"\xA5"*3+bytes(4), "Advertising release order")
    # Probe the controller boundary separately. Replace the scan response
    # during the first call so an eager snapshot of both records is visible.
    initial = b"\x1f"+ADVERT
    response = b"\x1f"+SCAN
    for cpu in pair.both:
        def control(slot, action, data, address, machine=cpu):
            slot = machine.origin(slot)
            if action == 2:
                machine.events.append((slot, action, data, address, machine.load(address, 6)))
                return
            machine.events.append((slot, action, machine.call_stack-data, machine.load(data, 32)))
            if action == 21:
                machine.store(context + field("Advertising.response"), response)

        def schedule(slot, settings, *_, machine=cpu):
            machine.events.append((machine.origin(slot), machine.call_stack-settings,
                                   machine.load(settings, 8)))
            return 0

        cpu.hook("le_control", control)
        cpu.hook("le_adv_start", schedule)
        cpu.write(CONTEXT, "I", context)
        cpu.write(context, "II", 0, sender)
        cpu.write(sender, "I", SLOTS)
    for kind in (0, 1, 2, 3, 0x10003):
        for cpu in pair.both:
            cpu.store(sender + field("Advertiser.local"), b"\xA5"*7)
        pair.call("le_adv_local", SLOTS, sender + field("Advertiser.local"), kind)
        local = (LOCAL, LOCAL[::-1])[kind & 1] if kind < 4 else b"\xA5"*6
        expected = [(SLOTS, 2, kind & 255, address, local)]
        require(pair.factory.events == pair.rebuilt.events == expected, "Controller local address")

    for mask in range(8):
        for cpu in pair.both:
            cpu.write(context + field("Advertising.parameters"), "HHBBB6sBB", 32, 64, 0, 0, 0, PEER,
                      mask, 3)
            cpu.store(context + field("Advertising.data"), initial+bytes(32))
        status = pair.call("le_adv_schedule", sender, result=True)
        settings = pack("<HHBBBB", 64, 2, mask.bit_count(), mask, 3, 0)
        expected = [(SLOTS, 2, 0, address, LOCAL), (SLOTS, 21, 60, initial),
                    (SLOTS, 22, 60, response), (SLOTS, 28, settings)]
        require(status == 0 and pair.factory.events == pair.rebuilt.events == expected,
                f"Advertising command snapshots {mask:#x}")

    # A live update forwards the host's pointer directly, even when the
    # initial schedule used a by-value copy of the same HCI record.
    host = PAYLOAD+160
    for name, action, record in (("le_adv_data", 21, initial),
                                 ("le_scan_response", 22, response)):
        for cpu in pair.both:
            cpu.store(host, record)
        pair.call(name, host)
        for cpu in pair.both:
            require(cpu.events == [(SLOTS, action, cpu.call_stack-host, record)],
                    f"{name} live advertising pointer")
    return pair.results()


def test_timeout(elf, app):
    pair = advertising_pair(elf, app)
    pair.windows += (*variables("le_layer", "le_event_memory"), (JIFFIES, 4))
    pair.call("packet_pool_init", EVENTS, 512, result=True)
    for cpu in pair.both:
        cpu.write(at("le_layer"), "II", EVENTS, EVENTS)
        cpu.write(at("le_layer", "worker.group"), "I", at("controller_workers"))
        cpu.write(at("hci_info", "event_mask[7]"), "B", 0x20)
        cpu.write(at("le_info"), "B", 1)
        cpu.write(JIFFIES, "I", 10)
    command(pair, 6, pack("<HHBBB6sBB", 32, 160, 1, 0, 1, PEER, 7, 0))
    command(pair, 10, b"\1")

    def advance(now):
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", now)
        left, right = (TaskTimers.process(cpu) for cpu in pair.both)
        require(left == right, "Timer delay")
        pair.bind_messages()
        pair.check("Directed advertising timer")
        return left

    require(advance(137) == 1, "One tick before timeout")
    require(advance(138) == 128, "Directed timeout initially repeats")
    pair.call("task_post", NAME, 0x400002, 0, 0, result=True)
    pair.call("task_wait", MESSAGE, result=True, budget=80000)
    require(pair.factory.read(CONTEXT, "I") == (0,), "Timeout released the slot")
    event = pair.call("packet_pop", EVENTS, result=True)
    require(event and pair.factory.load(event, 21) == b"\x3e\x13\x01\x3c"+bytes(17),
            "LE Connection Complete with advertising timeout")
    pair.call("packet_release", event)
    require(advance(139) == 0 and not list(timers(pair.factory, NORMAL)), "Timeout cancelled")
    return pair.results()
