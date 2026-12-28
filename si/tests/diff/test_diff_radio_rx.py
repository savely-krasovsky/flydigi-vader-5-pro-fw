"""Inject completed RX banks into the Classic link controller."""

from itertools import product
from struct import pack

from addresses import at, field, size
from machine import MEMCPY, require
from test_diff_acl_receive import RECEIVED, delivery, prepare, receive
from test_diff_classic_clock import CLOCK, STATE
from test_diff_discovery import DESCRIPTOR, DiscoveryPort
from test_diff_exchange import BASE, EXCHANGE, FRAMES, radio_frame
from test_diff_sniff import FIRST, LINKS, radio_link

RESUMED = at("classic_rx_resumed")
GOOD = 0x8f03
ERROR = 0x1CFC18


class ReceivePort(DiscoveryPort):
    # Observe the two links and their LMP owners, DMA descriptors,
    # ACL pools, quotas and receive-resume latch throughout the drain.
    ordered_windows = (*DiscoveryPort.ordered_windows, (LINKS, 640),
                       (FIRST, size("connections")), (EXCHANGE, size("ClassicExchange")),
                       (at("acl_tx_pool"), size("acl_tx_pool")),
                       (at("acl_rx_pool"), size("acl_rx_pool")),
                       (at("acl_rx_quotas"), size("acl_rx_quotas")), (RESUMED, 4))


def setup(elf, app):
    pair = prepare(elf, app, ReceivePort)
    pair.call("radio_sniff_init")
    pair.windows += ((RESUMED, 1), (DESCRIPTOR, 52))
    for cpu in pair.both:
        cpu.store(FRAMES, bytes(size("RadioFrame")))
        cpu.write(radio_link("afh_timer"), "B", 255)
        cpu.write(radio_link("link_flags"), "B", 0)
        cpu.write(radio_link("mode_flags"), "B", 0)
    for bank in (0, 1):
        pair.call("radio_prepare_rx", LINKS, bank)
    return pair


def fill(pair, bank, llid, data, status=GOOD):
    for cpu in pair.both:
        address, = cpu.read(radio_link("rx_buffer[0]")+4*bank, "I")
        cpu.store(address, data)
        cpu.write(radio_frame("rx_status[0]")+2*bank, "H", status)
        cpu.write(radio_frame("rx_header[0]")+2*bank, "H", (len(data) << 3) | llid)
        cpu.write(radio_frame("rx_control[0]")+bank, "B", 1)


def drain(pair, toggle=0, slot=0):
    for cpu in pair.both:
        cpu.write(radio_frame("rx_toggle"), "B", toggle)
    pair.call("radio_drain_rx", LINKS, slot, budget=50000)


def notification(pair, code=5):
    result = pair.call("task_wait", DESCRIPTOR, result=True)
    require(result == 13, "Controller mailbox")
    require(pair.factory.read(DESCRIPTOR, "III") == (0x400001, LINKS, code), "Packet event")


def deliver(pair, data):
    notification(pair)
    packet, = pair.factory.read(RECEIVED, "I")
    require(packet != RECEIVED, "Queued receive packet")
    receive(pair, delivery(packet, data))
    pair.call("classic_release_acl", packet + field("ReceivePacket.hci"))


def reassign_frame(pair, bank):
    # Both DMA fields refer to the descriptor that owned the bank at
    # entry. Enabling reception takes a fresh snapshot of the owner.
    other = at("classic_exchange", "frames[1]")
    for cpu in pair.both:
        cpu.store(FRAMES, bytes(2*size("RadioFrame")))
        cpu.write(radio_link("frame"), "I", FRAMES)
        for frame in (FRAMES, other):
            cpu.write(frame + field("RadioFrame.rx_control[0]")+bank, "B", 1)

        def switch(address, width, write, value, cpu=cpu):
            if address == BASE:
                cpu.write(radio_link("frame"), "I", other)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("radio_prepare_rx", LINKS, bank)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    buffer, = pair.factory.read(radio_link("rx_buffer[0]")+4*bank, "I")
    for offset in (field("RadioFrame.rx_pointer"), field("RadioFrame.lmp_rx_pointer")):
        require(pair.factory.read(FRAMES+offset+2*bank, "H") == (buffer-EXCHANGE,),
                "ACL and LMP pointers stay together")
    require(pair.factory.read(radio_frame("rx_control[0]")+bank, "B") == (1,),
            "Previous bank remains held")
    require(pair.factory.read(other + field("RadioFrame.rx_control[0]")+bank, "B") == (0,),
            "Current bank enabled")
    require(pair.factory.read(other + field("RadioFrame.link_control[0]")+2*bank, "H") == (0x4000,),
            "Current link enabled")


def observe_packet(pair, bank, llid, data, expected):

    # Mirror only the packet bytes. The ACL and LMP paths inspect the
    # completed bank in place. Redirect a subsequent ROM payload copy
    # to the same backing RAM.
    mirror = 0x30000
    fill(pair, bank, llid, data)
    pointer = radio_link("rx_buffer") + 4*bank
    traces = []
    source, = pair.factory.read(pointer, "I")
    for cpu in pair.both:
        require(cpu.read(pointer, "I") == (source,), "ACL bank address")
        cpu.write(pointer, "I", mirror)
        trace = []
        traces.append(trace)

        def observe(address, width, write, value, cpu=cpu, trace=trace):
            pos = address - mirror
            if not 0 <= pos < len(data):
                return cpu.mmio(address, width, write, value)
            require(not write and width == 1, "RX packet octet")
            trace.append(pos)
            return cpu.read(source+pos, "B")[0]

        def copy(dst, src, size, unused, cpu=cpu, trace=trace):
            if src == mirror:
                # The ROM copy runs inside the bank drain. Both a newly
                # allocated packet and a continuation use this frame.
                require(cpu.cpu.get_reg("sp") == cpu.call_stack-96, "RX drain frame")
                trace.append(("copy", size))
                src = source
            return cpu.copy(dst, src, size, unused)

        cpu.cpu.set_mmio(observe)
        cpu.hook(MEMCPY, copy)
    drain(pair, bank)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.hook(MEMCPY, cpu.copy)
        cpu.write(pointer, "I", source)
    require(traces == [expected, expected], f"RX packet byte order {traces}")


def packet_handoff(pair, data):
    # Change the descriptor when the receiver takes the completed bank's
    # buffer pointer. Both ACL starts and continuations keep that payload,
    # but they rearm the frame selected immediately after the pointer read.
    mirror = 0x30000
    other = at("classic_exchange", "frames[1]")
    for bank, llid, start in ((0, 2, 0), (1, 1, 8)):
        frame, pointer = field("RadioLink.frame"), field(f"RadioLink.rx_buffer[{bank}]")
        for cpu in pair.both:
            cpu.store(FRAMES, bytes(2*size("RadioFrame")))
            cpu.write(radio_link("frame"), "I", FRAMES)
            cpu.write(other + field("RadioFrame.rx_control[0]")+bank, "B", 1)
        fill(pair, bank, llid, data[start:start+8])
        traces = []
        for cpu in pair.both:
            trace = []
            traces.append(trace)

            def observe(address, width, write, value, cpu=cpu, trace=trace):
                offset = address - mirror
                if not 0 <= offset <= size("RadioLink") - width:
                    return cpu.mmio(address, width, write, value)
                if write:
                    cpu.store(LINKS+offset, value.to_bytes(width, "little"))
                    return
                if offset in (frame, pointer):
                    trace.append(offset)
                if offset == pointer:
                    cpu.write(radio_link("frame"), "I", other)
                return int.from_bytes(cpu.load(LINKS+offset, width), "little")

            cpu.cpu.set_mmio(observe)
        pair.call("radio_drain_rx", mirror, 0, budget=50000)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(radio_frame("rx_control[0]")+bank, "B") == (1,) and
                    cpu.read(other + field("RadioFrame.rx_control[0]")+bank, "B") == (0,),
                    "Rearm the new frame")
            packet, = cpu.read(radio_link("rx"), "I")
            require(packet and
                    cpu.load(packet + field("ReceivePacket.data"), start+8) == data[:start+8],
                    "Keep completed bank bytes")
        require(traces[0] == traces[1] == [frame, pointer, frame], f"ACL bank owner {traces}")
    for cpu in pair.both:
        cpu.write(radio_link("frame"), "I", FRAMES)
        cpu.write(radio_frame("rx_control[1]"), "B", 0)
    fill(pair, 0, 1, data[16:])
    drain(pair)
    deliver(pair, data)


def test_radio_rx(elf, app):
    pair = setup(elf, app)
    data = pack("<HH", 37, 0x41) + bytes(range(37))
    observe_packet(pair, 0, 2, data, [1, 0, ("copy", len(data))])
    deliver(pair, data)
    observe_packet(pair, 0, 2, data[:12], [1, 0, ("copy", 12)])
    observe_packet(pair, 1, 1, data[12:], [("copy", len(data)-12)])
    deliver(pair, data)
    for toggle, split in product((0, 1), range(4, len(data)+1)):
        fill(pair, toggle, 2, data[:split])
        if split != len(data):
            fill(pair, toggle ^ 1, 1, data[split:])
        drain(pair, toggle)
        require(pair.factory.read(radio_link("rx"), "I") == (0,), "Reassembled in the radio")
        deliver(pair, data)

    for first, second in ((data[:8], data), (data[:8], data[8:]+b"x")):
        fill(pair, 0, 2, first)
        drain(pair)
        require(pair.factory.read(radio_link("rx"), "I") != (0,), "First fragment saved")
        fill(pair, 1, 2 if second == data else 1, second)
        drain(pair)
        if second == data:
            deliver(pair, data)
        else:
            require(pair.factory.read(radio_link("rx"), "I") == (0,),
                    "Excess continuation released")

    for bank in (0, 1):
        fill(pair, bank, 1, b"orphan")
        drain(pair)
        fill(pair, bank, 2, pack("<HH", 2044, 65))
        drain(pair)
        pair.call("radio_block_rx", LINKS)
        fill(pair, bank, 2, data)
        drain(pair)
        deliver(pair, data)
        require(pair.factory.read(radio_link("rx_state"), "B") == (1 << bank,), "Bank held")
        pair.call("radio_resume_rx", LINKS)
        require(pair.factory.read(radio_frame("rx_control[0]")+bank, "B") == (0,),
                "Bank re-enabled")

    packet_handoff(pair, data)
    for cpu in pair.both:
        cpu.write(radio_link("discard_acl"), "B", 1)
    fill(pair, 0, 2, data)
    drain(pair)
    notification(pair)
    receive(pair)
    for bank in (0, 1):
        reassign_frame(pair, bank)
    receive_handoff(pair, data)
    return pair.results()


def receive_handoff(pair, data):
    # Publish the next frame while AFH reads the clock, then while the ACL
    # allocator is handing a real packet to the controller.
    other = at("classic_exchange", "frames[1]")
    index, = pair.factory.read(radio_link("index"), "B")
    packet = pair.call("receive_alloc", index, len(data), result=True)
    require(packet, "Packet reserved for the receive handoff")
    for llid in (3, 2):
        for cpu in pair.both:
            cpu.store(FRAMES, bytes(2*size("RadioFrame")))
            cpu.write(radio_link("frame"), "I", FRAMES)
            cpu.write(radio_link("rx_state"), "BB", 0, 0)
            cpu.write(other + field("RadioFrame.rx_control[0]"), "B", 1)
            cpu.regs[CLOCK] = 100

            def switch(address, width, write, value, cpu=cpu):
                if address == CLOCK and not write:
                    cpu.write(radio_link("frame"), "I", other)
                return cpu.mmio(address, width, write, value)

            def allocate(link, size, *_, cpu=cpu):
                require((link, size) == (index, len(data)), "Complete ACL allocation")
                cpu.write(radio_link("frame"), "I", other)
                return packet

            if llid == 3:
                cpu.cpu.set_mmio(switch)
            else:
                cpu.hook(cpu.symbols["receive_alloc"], allocate)

        afh = pack("<BIB", 120, 200, 1) + bytes([255] * 9 + [127])
        fill(pair, 0, llid, afh if llid == 3 else data)
        drain(pair)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(radio_link("frame"), "I") == (other,), "Receive owner changed")
            require(cpu.read(radio_frame("rx_control[0]"), "B") == (0,) and
                    cpu.read(other + field("RadioFrame.rx_control[0]"), "B") == (1,),
                    "Enable the original bank")
        if llid == 3:
            timer, = pair.factory.read(radio_link("afh_timer"), "B")
            require(timer < 8, "AFH change scheduled")
            pair.call("slot_timer_release", timer)
            for cpu in pair.both:
                cpu.write(radio_link("afh_timer"), "B", 255)
        else:
            deliver(pair, data)


def test_status(elf, app):
    pair = setup(elf, app)
    for slot, status in product((0, 1, 2), range(256)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0x12345
            cpu.regs[ERROR] = (status-128) & 0xffffffff
            cpu.write(radio_link("sequence_error"), "B", 6 if slot == 2 else 0xff)
            cpu.write(radio_link("frequency_samples"), "B", status % 64)
            cpu.write(radio_link("power_control.samples"), "H", 0)
            cpu.write(radio_frame("primary.rssi[2]"), "H", ((status%33) << 8) | status)
        fill(pair, 0, 0, b"", status << 8)
        try:
            drain(pair, slot=slot)
        except AssertionError as error:
            raise AssertionError(f"Slot {slot} status {status:#x} {error}") from error
    for flags, mode, window in product((0, 4, 8, 12), (0, 1, 8, 9), (0, 1)):
        for cpu in pair.both:
            cpu.write(radio_link("wide_window"), "B", window)
            cpu.write(radio_link("link_flags"), "B", flags)
            cpu.write(radio_link("mode_flags"), "B", mode)
            cpu.write(radio_link("frequency_samples"), "B", 1)
            cpu.write(radio_link("power_control.samples"), "H", 0)
            cpu.write(radio_frame("rx_bit"), "H", 430)
        fill(pair, 0, 2, b"", GOOD)
        fill(pair, 1, 2, b"", GOOD)
        drain(pair, slot=1)
    return pair.results()


def test_power(elf, app):
    pair = setup(elf, app)
    for count, reading, flags in product((0, 5, 6, 11, 12, 17, 18, 255),
                                         (0, 7, 8, 9, 27, 28, 32 << 8), (0, 1, 2, 4, 8, 16, 24)):
        for cpu in pair.both:
            cpu.write(radio_link("power_control"), "BBBxH", flags, count, count, 5000)
            cpu.write(radio_frame("primary.rssi[2]"), "H", reading)
        fill(pair, 0, 0, b"", GOOD)
        try:
            drain(pair, slot=1)
        except AssertionError as error:
            raise AssertionError(f"Power {count} {reading} {flags} {error}") from error
        if not flags & 4 and pair.factory.read(radio_link("power_control.flags"), "B")[0] & 4:
            notification(pair, 11)
    power_deadlines(pair)
    role_handoff(pair)
    observe_power_request(pair)
    frequency_handoff(pair)
    return pair.results()


def power_deadlines(pair):
    # Two good banks share one power sample per slot. Only a request
    # opposite to the previous one uses the shortest retry interval.
    intervals = (10, 100, 1000, 5000)
    for toggle, reading, reverse, band in product((0, 1), (0, 32 << 8), (False, True), range(4)):
        decrease = reading == 0
        before = (1, 0) if decrease != reverse else (0, 1)
        wait = intervals[0 if reverse else band]
        for elapsed in (wait - 1, wait, 0xffff):
            for cpu in pair.both:
                cpu.write(radio_link("power_control"), "BBBxH", band << 3, *before, elapsed)
                cpu.write(radio_frame("primary.rssi[2]"), "H", reading)
            for bank in (0, 1):
                fill(pair, bank, 0, b"", GOOD)
            drain(pair, toggle, slot=1)
            if elapsed == wait:
                notification(pair, 11)
                direction = 1 if decrease else 2
                require(pair.factory.read(DESCRIPTOR+12, "I") == (direction,), "Power direction")
                count = 1 if reverse else 2
                after = (count, 0) if decrease else (0, count)
                expected = (4, *after, 0)
            else:
                expected = (band << 3, *before, (elapsed+1) & 0xffff)
            require(pair.factory.read(radio_link("power_control"), "BBBxH") == expected,
                    f"Power timer {toggle=} {reading=} {reverse=} {band=} {elapsed=}")


def observe_power_request(pair):
    # Back the callback window with the link so the test can observe
    # publication of the pending bit before the retry interval changes.
    link = 0x30000
    flags, decreases, increases = (field(f"RadioLink.power_control.{name}")
                                   for name in ("flags", "decreases", "increases"))
    queues = [field(f"RadioLink.{name}") for name in ("received", "control", "user")]
    directions = ((0, decreases, increases), (32 << 8, increases, decreases))
    # A reversal uses the shortest interval. Each new request advances
    # one counter and clears the other, up to the terminal retry band.
    bands = ((5, 0), (6, 1), (11, 1), (12, 2), (17, 2), (18, 3), (255, 3))
    for (reading, counter, opposite), (attempts, interval) in product(directions, bands):
        traces = []
        for cpu in pair.both:
            for head in queues:
                cpu.write(LINKS+head, "II", link+head, link+head)
            cpu.write(radio_link("power_control"), "BBBxH", 24, attempts, attempts, 10)
            cpu.write(radio_frame("primary.rssi[2]"), "H", reading)
            trace = []
            traces.append(trace)

            def observe(address, width, write, value, cpu=cpu, trace=trace):
                offset = address - link
                if not 0 <= offset <= size("RadioLink") - width:
                    return cpu.mmio(address, width, write, value)
                if offset in (flags, decreases, increases):
                    trace.append((offset, value if write else None))
                if write:
                    cpu.store(LINKS+offset, value.to_bytes(width, "little"))
                else:
                    return int.from_bytes(cpu.load(LINKS+offset, width), "little")

            cpu.cpu.set_mmio(observe)
        fill(pair, 0, 0, b"", GOOD)
        pair.call("radio_drain_rx", link, 1, budget=50000)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            for head in queues:
                cpu.write(LINKS+head, "II", LINKS+head, LINKS+head)
        require(traces[0] == traces[1], f"Power sample order {traces}")
        writes = [(offset, value) for offset, value in traces[0] if value is not None]
        pending = 4 | interval << 3
        expected = [(flags, 28)]
        if attempts < 18:
            expected.append((counter, attempts + 1))
        expected.extend(((flags, pending), (opposite, 0), (flags, pending)))
        require(writes == expected, f"Power request after {attempts} attempts {writes}")
        pair.call("task_wait", DESCRIPTOR, result=True)
        require(pair.factory.read(DESCRIPTOR, "III") == (0x400001, link, 11),
                "Power change reaches the controller")


def role_handoff(pair):
    # A switch can finish while the receiver is collecting the clock error.
    # Only a link that is still master may start a power control sample.
    for role in (8, 0):
        for cpu in pair.both:
            cpu.write(radio_link("link_flags"), "B", role ^ 8)
            cpu.write(radio_link("power_control"), "BBBxH", 0, 0, 0, 0)

            def switch(address, width, write, value, cpu=cpu):
                if address == ERROR and not write:
                    flags, = cpu.read(radio_link("link_flags"), "B")
                    cpu.write(radio_link("link_flags"), "B", (flags & ~8) | role)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(switch)
        fill(pair, 0, 0, b"", GOOD)
        drain(pair, slot=1)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(radio_link("link_flags"), "B") == (role,), "Current receive role")
            require(cpu.read(radio_link("power_control.samples"), "H") == (int(not role),),
                    "Sample only as master")


def frequency_handoff(pair):
    # The clock correction and the power request do not take their
    # descriptor snapshots at the same point in the interrupt.
    other = at("classic_exchange", "frames[1]")
    mirror = 0x30000
    first, second = (field(f"RadioFrame.primary.rssi[{i}]") for i in (3, 2))
    traces = []
    for cpu in pair.both:
        cpu.store(other, bytes(size("RadioFrame")))
        cpu.write(radio_link("frequency_samples"), "B", 1)
        cpu.write(radio_link("frequency_error"), "h", 0)
        cpu.write(radio_link("power_control"), "BBBxH", 0, 0, 0, 10)
        cpu.write(radio_frame("primary.pll"), "I", 0)
        cpu.write(radio_frame("primary.rssi[2]"), "H", 0)
        # At gain zero, 27 is in the dead band and 28 requests more
        # power. Publish the second value on the first RSSI read.
        cpu.write(other + field("RadioFrame.primary.rssi[2]"), "H", 27)
        cpu.regs[ERROR] = 60
        trace = []
        traces.append(trace)

        def switch(address, width, write, value, cpu=cpu, trace=trace):
            if address == ERROR and not write:
                cpu.write(radio_link("frame"), "I", mirror)
            pos = address - mirror
            if 0 <= pos <= size("RadioFrame") - width:
                if write:
                    cpu.store(other+pos, value.to_bytes(width, "little"))
                    return
                trace.append((pos, width))
                if pos == first:
                    cpu.write(other + field("RadioFrame.primary.rssi[2]"), "H", 0xC0DC)
                return int.from_bytes(cpu.load(other+pos, width), "little")
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    fill(pair, 0, 0, b"", GOOD)
    drain(pair, slot=1)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(radio_link("frame"), "I", other)
        require(cpu.read(radio_frame("primary.pll"), "i") == (-43,) and
                cpu.read(other + field("RadioFrame.primary.pll"), "I") == (0,),
                "Correct the PLL on the frame that supplied the error sample")
    require(traces[0] == traces[1] == [(first, 2), (second, 2)], f"RSSI latch order {traces}")
    notification(pair, 11)
    require(pair.factory.read(DESCRIPTOR+12, "I") == (2,), "Increase power for the new frame")


def control_header(pair):
    # The transaction bit shares the opcode byte. Retain that sample
    # while looking up the connection for an unsniff.
    for bank, transaction, opcode in product((0, 1), (0, 1), (0x30, 0x06, 0x78)):
        command = bytes([opcode | transaction])
        if opcode == 0x06:
            command += b"\x18"
        if opcode == 0x78:
            # Read the instant high to low and then the enable flag.
            # A disabled AFH map leaves the LMP transaction unchanged.
            command += pack("<IB", 0x1020304, 0) + bytes(10)
            order = [0, 4, 3, 2, 1, 5]
            after = 1 - transaction
        else:
            order = list(range(len(command)))
            after = transaction
        for cpu in pair.both:
            cpu.write(FIRST, "B", 1-transaction)
        observe_packet(pair, bank, 3, command, order)
        for cpu in pair.both:
            require(cpu.read(FIRST, "B") == (after,), "LMP transaction ID")


def observe_rx_banks(pair):
    # Mirror the DMA descriptor only. A change of toggle between the two
    # reads invalidates both controls. A completion after the second read
    # belongs to the next interrupt. Rearming a stalled bank also ends
    # this drain without consuming the other bank.
    mirror = 0x30000
    toggle, link_control, status, header = (
        field(f"RadioFrame.{name}")
        for name in ("rx_toggle", "link_control", "rx_status", "rx_header"))
    ready = [field(f"RadioFrame.rx_control[{bank}]") for bank in (0, 1)]
    for first, event in product((0, 1), ("busy", "flip", "late", "stalled", "blocked", "both")):
        stalled = event in ("stalled", "blocked")
        for bank in (0, 1):
            fill(pair, bank, 0, b"")
        traces, registers = [], []
        for cpu in pair.both:
            cpu.write(radio_link("frame"), "I", mirror)
            cpu.write(radio_link("link_flags"), "B", 2 if event == "busy" else 0)
            cpu.write(radio_link("rx_blocked"), "BB", event == "blocked",
                      (1 << first) if stalled else 0)
            if event == "late":
                cpu.write(radio_frame("rx_control[0]")+(first ^ 1), "B", 0)
            trace, accesses = [], []
            traces.append(trace)
            registers.append(accesses)

            def observe(address, width, write, value, cpu=cpu, trace=trace, accesses=accesses):
                pos = address - mirror
                if not 0 <= pos <= size("RadioFrame") - width:
                    return cpu.mmio(address, width, write, value)
                # The controls, the transmit headers, and the status and
                # header of each receive bank follow each other.
                if link_control <= pos < link_control + 16:
                    accesses.append((pos, width, write))
                if write:
                    cpu.store(FRAMES+pos, value.to_bytes(width, "little"))
                    return
                trace.append(pos)
                if event == "flip" and pos == toggle and len(trace) > 1:
                    return first ^ 1
                if event == "late" and pos == status + 2*first:
                    cpu.write(radio_frame("rx_control[0]")+(first ^ 1), "B", 1)
                return int.from_bytes(cpu.load(FRAMES+pos, width), "little")

            cpu.cpu.set_mmio(observe)
        drain(pair, first)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            cpu.write(radio_link("frame"), "I", FRAMES)
        # A reentrant drain must leave the previous RX owner in charge.
        snapshot = [] if event == "busy" else [toggle, *ready, toggle]
        require(traces[0] == traces[1] and traces[0][:4] == snapshot,
                f"RX toggle and ready snapshot {event} {traces}")
        # The link is disabled before the status and header halfwords
        # are sampled. Rearming a stalled bank only updates its control.
        order = [first, first ^ 1] if event == "both" else [first] if event == "late" else []
        accesses = []
        for bank in order:
            control = link_control + 2*bank
            update = [(control, 2, False), (control, 2, True)]
            accesses += update
            accesses += [(status + 2*bank, 2, False), (header + 2*bank, 2, False)]
            accesses += update
        if event == "stalled":
            control = link_control + 2*first
            accesses = [(control, 2, False), (control, 2, True)]
        require(registers[0] == registers[1] == accesses,
                f"RX bank register order {event} {registers}")
        expected = 1 << (first ^ 1)
        if event in ("busy", "flip", "blocked"):
            expected = 3
        elif event == "both":
            expected = 0
        low, high = pair.factory.read(radio_frame("rx_control"), "BB")
        require(((low & 1) | ((high & 1) << 1)) == expected, f"RX banks left ready {event}")
        busy = bool(pair.factory.read(radio_link("link_flags"), "B")[0] & 2)
        require(busy == (event == "busy"), f"RX busy latch after {event}")


def expect_radio_assert(pair, name, entry, *args, reason="out of buffers"):
    """Stop both CPUs at the BR23 assertion, before its permanent interrupt lock."""
    class RadioAssertion(Exception):
        pass

    def stop(*_):
        raise RadioAssertion

    for cpu in pair.both:
        cpu.hook(cpu.symbols["cpu_assert_debug"], stop)
        try:
            cpu.call(cpu.symbols[name], *args, budget=50000)
        except RadioAssertion:
            continue
        raise AssertionError(f"{name} continued after {reason}")
    pair.check(f"{name} {reason}")


def test_pending(elf, app):

    pair = setup(elf, app)
    pair.call("list_add_tail", LINKS, STATE)
    pair.call("receive_limit", 0, 1)
    data = pack("<HH", 3, 0x41) + b"abc"
    for bank in (0, 1):
        held = pair.call("receive_alloc", 0, 256, result=True)
        for cpu in pair.both:
            cpu.write(RESUMED, "B", 1)
        fill(pair, bank, 2, data)
        drain(pair)
        require(pair.factory.read(radio_link("rx_pending"), "B") == (1 << bank,),
                "Pending allocation")
        pair.call("radio_release_packet", held, budget=50000)
        require(pair.factory.read(radio_link("rx_pending"), "B") == (0,), "Retried allocation")
        deliver(pair, data)

    observe_rx_banks(pair)
    control_header(pair)
    for control in (b"\x06\x18", b"\x31", b"\x78"+pack("<IB", 500, 1)+bytes(10),
                    b"\x79"+pack("<IB", 0, 0)+bytes(10)):
        fill(pair, 0, 3, control)
        drain(pair)
        require(pair.factory.read(RECEIVED, "I") == (RECEIVED,), "Consumed by radio")
    fill(pair, 1, 3, b"\x02\0")
    drain(pair)
    notification(pair)
    packet, = pair.factory.read(RECEIVED, "I")
    receive(pair, (FIRST, packet, (0,)))
    counts, reached = pair.results()

    # Before the first host release there is no resume path. The
    # same quota failure marks the bank pending and then asserts.
    pair = setup(elf, app)
    pair.call("list_add_tail", LINKS, STATE)
    pair.call("receive_limit", 0, 1)
    held = pair.call("receive_alloc", 0, 256, result=True)
    require(held and pair.factory.read(RESUMED, "B") == (0,), "No host releases yet")
    fill(pair, 1, 2, data)
    expect_radio_assert(pair, "radio_drain_rx", at("radio_drain_rx"), LINKS, 0)
    require(pair.factory.read(radio_link("rx_state"), "B") == (2,) and
            pair.factory.read(radio_link("rx_pending"), "B") == (2,),
            "Second RX bank blocked and pending")
    calls, covered = pair.results()
    return counts + calls, reached | covered
