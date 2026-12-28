"""Radio-to-controller notifications including live connections and slot limits."""

from struct import pack

from diff_discovery import DATA, INFO, PEER, REQUEST, event, intervals, setup
from diff_lmp_release import DecoderPort, IDLE, connected, delays
from diff_radio import CONFIG
from diff_radio_link import open_link
from diff_sniff import FIRST, SECOND, pop
from machine import require


def notify(pair, link, kind, value=0, size=0, *, reads=None):
    # The second word selects the layout. A raw HCI event has no link,
    # and a power request carries just the low byte of its last word.
    mirror = 0x30000
    traces = []
    for cpu in pair.both:
        cpu.write(DATA+96, "4I", link, kind, value, size)
        if reads is None:
            continue
        trace = []
        traces.append(trace)

        def observe(address, width, write, value, cpu=cpu, trace=trace):
            pos = address - mirror
            if not 0 <= pos < 16:
                return cpu.mmio(address, width, write, value)
            require(not write and pos+width <= 16, "Link notification read")
            trace.append((pos, width))
            return int.from_bytes(cpu.load(DATA+96+pos, width), "little")

        cpu.cpu.set_mmio(observe)
    pair.call("lmp_event", 0x1E1F980, DATA+96 if reads is None else mirror, budget=100000)
    if reads is not None:
        for cpu, trace in zip(pair.both, traces):
            cpu.cpu.set_mmio(cpu.mmio)
            require(trace == reads, f"Link notification {kind} reads {trace}")


def compare(elf, app):
    pair = setup(elf, app, DecoderPort)
    first = open_link(pair, 0, 0)
    second = open_link(pair, 1, 1)
    for cpu in pair.both:
        def wait(ticks, *_, machine=cpu):
            machine.events.append(("delay", ticks))
            # Opening the second link yields after reserving its handle.
            # Model a stale stage update while the receive limit takes effect.
            if machine.read(SECOND+88, "H") == (49,) and not machine.read(SECOND+116, "I")[0]:
                require(machine.read(SECOND+32, "II") == (SECOND+32, SECOND+32),
                        "Initialize the pending queue before yielding")
                machine.write(SECOND+40, "B", 10)

        cpu.hook(cpu.symbols.get("task_delay", 0x1908), wait)
        cpu.write(REQUEST+6, "B", 1)
        cpu.write(INFO+146, "B", 5)
    notify(pair, first, 1, reads=[(4, 4), (8, 4), (0, 4)])
    require(pair.factory.read(FIRST+88, "H") == (48,), "First ACL handle")
    require(pair.factory.read(FIRST+40, "3B") == (0, 2, 0), "Requesting features")
    require(pair.factory.read(FIRST+140, "I") == (0x1E1F0EC,), "Remote name handler")
    require(intervals(pair) == [5000], "Remote name timeout")
    require(pop(pair, first) == b"\x4e" + pair.factory.load(INFO+121, 8), "Exchange features")
    notify(pair, second, 1, 1)
    delays(pair, 2)
    require(pair.factory.read(SECOND+88, "H") == (49,), "Second ACL handle")
    require(pair.factory.read(SECOND+40, "3B") == (0, 62, 1), "Incoming link")
    require(pair.factory.read(SECOND+45, "B") == (5,), "Default policy")
    require(pair.factory.read(0x114C4, "B") == (60,), "First link limited")
    notify(pair, first, 6, 3)
    require(pop(pair, first) == b"\x5a\x03", "Local max slots")
    notify(pair, first, 7, 1)
    require(pop(pair, second) == b"\x5b\x01", "Peer max slots")
    notify(pair, first, 5)
    notify(pair, first, 10)
    require(event(pair) == bytes.fromhex("13 05 01 3000 0100"), "One packet completed")
    for peer, local in ((0, 0), (0, 4), (4, 0), (4, 4)):
        for cpu in pair.both:
            cpu.write(FIRST+97, "B", peer)
            cpu.write(INFO+128, "B", local)
        for kind in (0, 1, 2, 3):
            notify(pair, first, 11, kind, reads=[(4, 4), (0, 4), (8, 1)])
            expected = None
            if kind in (1, 2):
                expected = bytes([254, 31, kind-1]) if peer and local else bytes([66-kind*2, 0])
            require(pop(pair, first) == expected, "Power negotiation")
    # A power step only reports saturation on a quiet ACL link.
    for cpu in pair.both:
        cpu.write(CONFIG, "H", 5)
        cpu.write(first+184, "b", 3)
        cpu.write(FIRST, "B", 0)
    pair.call("lmp_power_increase", 0x1E1CF14, FIRST)
    require(pop(pair, first) is None, "No limit reached")
    pair.call("lmp_power_increase", 0x1E1CF14, FIRST)
    require(pop(pair, first) == b"\x42", "Maximum power reached")

    # In DUT mode a power step below the limit returns immediately.
    # Saturating the next step reports the limit on the test link.
    for cpu in pair.both:
        cpu.write(first+276, "I", DATA)
        cpu.write(first+184, "b", 3)
    pair.call("lmp_power_increase", 0x1E1CF14, FIRST)
    require(pop(pair, first) is None, "Test link still below its limit")
    pair.call("lmp_power_increase", 0x1E1CF14, FIRST)
    require(pop(pair, first) == b"\x42", "Test link reached maximum power")
    for cpu in pair.both:
        cpu.write(first+276, "I", 0)

    # The power callback may publish the next link before the queue check.
    for cpu in pair.both:
        def increase(link, relative, step, _, machine=cpu):
            require((link, relative, step) == (first, 1, 1), "Relative power step")
            machine.write(FIRST+116, "I", second)
            return 2

        def busy(link, *_, machine=cpu):
            machine.events.append(("busy", link))
            return 0

        cpu.hook(cpu.symbols.get("radio_set_power", 0x1E22226), increase)
        cpu.hook(cpu.symbols.get("radio_tx_empty", 0x1E2258C), busy)
    pair.call("lmp_power_increase", 0x1E1CF14, FIRST)
    for cpu in pair.both:
        require(("busy", second) in cpu.events, "Check the current transmit queue")
        cpu.write(FIRST+116, "I", first)
    require(pop(pair, second) is None, "Suppress report with queued traffic")
    notify(pair, first, 2, DATA, 6, reads=[(4, 4), (12, 1), (8, 4)])
    require(event(pair) == PEER, "Raw HCI event")
    for kind in (0, 8, 12, 14):
        notify(pair, second, kind)
    notify(pair, first, 13, 22)
    delays(pair, 40)
    require(event(pair) == IDLE, "Silent detach after name request")
    notify(pair, second, 3)
    delays(pair, 1, 40)
    require(event(pair) == bytes.fromhex("03 0b 08 0000") + PEER[::-1] + b"\1\0", "Incoming timeout")
    require(event(pair) == IDLE, "All links released")
    notify(pair, first, 3)
    return pair.results()


def compare_completion(elf, app):
    # H and 2 both encode a little-endian word. Check the descriptor
    # at the HCI boundary as well as the complete event in compare().
    pair, link = connected(elf, app, DecoderPort)
    for cpu in pair.both:
        def emit(code, fields, links, handle, machine=cpu):
            count, = machine.read(machine.cpu.get_reg("sp"), "I")
            machine.events.append((code, machine.load(fields, 4), links, handle, count))

        cpu.hook(cpu.symbols.get("lmp_emit_event", 0x1E1CAFC), emit)
    for handle in (0x30, 0x123):
        for cpu in pair.both:
            cpu.write(FIRST+88, "H", handle)
        notify(pair, link, 10, reads=[(4, 4), (0, 4)])
        for cpu in pair.both:
            require((19, b"1H2\0", 1, handle, 1) in cpu.events,
                    f"Completed packets for {handle:#x}: {cpu.events}")
    return pair.results()


def compare_page(elf, app):
    pair = setup(elf, app, DecoderPort)
    first = open_link(pair, 0, 1)
    second = open_link(pair, 1, 0)
    notify(pair, first, 1, 1)
    for cpu in pair.both:
        def delayed(ticks, *_, machine=cpu):
            require(ticks == 2, "Peer receive limit delay")
            require(machine.read(SECOND+88, "H") == (49,), "Reserve second ACL handle")
            machine.write(REQUEST+6, "B", 0)
            machine.write(SECOND+40, "H", 0xffff)

        def start(master, packet, command, _, machine=cpu):
            require((master, packet) == (SECOND, 0) and command, "Initial master request")
            require(machine.read(command, "I") == (0,), "Empty master command")
            require(machine.read(SECOND+40, "3B") == (0, 1, 0), "Master starts at feature exchange")
            require(machine.read(SECOND+80, "I") == (0,), "Name request was withdrawn")
            require(machine.read(SECOND+140, "I") == (machine.symbols.get("lmp_master", 0x1E1EAE0),),
                    "Publish the master handler before dispatch")
            machine.events.append(("master", master))

        cpu.write(REQUEST+6, "B", 1)
        cpu.hook(cpu.symbols.get("task_delay", 0x1908), delayed)
        cpu.hook(cpu.symbols.get("lmp_master", 0x1E1EAE0), start)
    notify(pair, second, 1, reads=[(4, 4), (8, 4), (0, 4)])
    require(("master", SECOND) in pair.factory.events, "Read the page request after yielding")
    require(pair.factory.read(SECOND+80, "I") == (1,), "Publish connection after dispatch")
    return pair.results()


def compare_voice(elf, app):
    pair, link = connected(elf, app, DecoderPort)
    pair.call("lmp_key_request", 0x1E1DD74, link)
    require(event(pair) == b"\x17\6"+PEER, "Key request")
    for cpu in pair.both:
        cpu.store(FIRST+58, bytes(range(16)))
    pair.call("lmp_key_notification", 0x1E1DD50, FIRST)
    require(event(pair) == b"\x18\x17"+PEER+bytes(range(16))+b"\0", "Key notification")
    class UnsupportedMode(Exception):
        pass

    def stop(*_):
        raise UnsupportedMode

    for kind, air in ((0, 2), (2, 3), (2, 2), (2, 0), (2, 1)):
        esco = pair.call("lmp_malloc", 0x1E1CD82, 28, result=True)
        for cpu in pair.both:
            cpu.write(FIRST+124, "I", esco)
            cpu.write(esco, "BBB", 0x21, 0, kind)
            cpu.write(esco+6, "10BHH", 9, 2, 0, 2, 12, 4, 7 if kind else 1,
                      12 if kind else 2, air, 0, 32, 60)
        if air <= 1:
            for cpu in pair.both:
                cpu.write(DATA+96, "4I", link, 9, 0, 0)
                cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), stop)
                try:
                    cpu.call(cpu.symbols.get("lmp_event", 0x1E1F980), DATA+96, budget=50000)
                except UnsupportedMode:
                    continue
                raise AssertionError("Expected an unsupported voice mode assertion")
            pair.check("Unsupported voice mode after radio setup")
        else:
            notify(pair, link, 9)
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Exit sniff first")
        if air > 1:
            if kind:
                expected = bytes.fromhex("2c 11 00 2100") + PEER + pack("<3BHHB", 2, 12, 4, 32, 60, air)
            else:
                expected = bytes.fromhex("03 0b 00 2100") + PEER + b"\0\0"
            require(event(pair) == expected, "Voice connection complete")
        notify(pair, link, 9)
        require(event(pair) is None, "Already active")
        pair.call("lmp_voice_stop", 0x1E1E0CC, FIRST, 0, budget=50000)
        require(pop(pair, link) == b"\x5a\5", "Restore slots")
    # The BR/EDR event snapshots its negotiation parameters. Both callbacks
    # can change the connection used for subsequent work.
    replacement = open_link(pair, 1, 1)
    previous, active, complete = [
        pair.call("lmp_malloc", 0x1E1CD82, 28, result=True) for _ in range(3)]
    for cpu in pair.both:
        cpu.write(previous, "BBB", 0x21, 0, 0)
        cpu.write(previous+6, "10BHH", 9, 2, 0, 2, 12, 4, 7, 12, 3, 0, 32, 60)
        cpu.write(active, "BBB", 0x22, 0, 2)
        cpu.write(complete, "BBB", 0x23, 0, 2)
        cpu.write(complete+6, "10BHH", 9, 2, 0, 2, 18, 6, 7, 12, 2, 0, 40, 48)
        cpu.write(FIRST+124, "I", previous)

        def resume(connection, *_, machine=cpu):
            machine.write(connection+116, "I", replacement)
            machine.write(connection+124, "I", active)

        def activate(owner, parameters, kind, *_, machine=cpu):
            machine.events.append(("voice open", owner, parameters, kind))
            machine.write(FIRST+124, "I", complete)

        cpu.hook(cpu.symbols.get("sniff_exit", 0x1E26FE2), resume)
        cpu.hook(cpu.symbols.get("radio_voice_open", 0x1E26904), activate)
    notify(pair, link, 9)
    for cpu in pair.both:
        require(("voice open", replacement, previous+6, 2) in cpu.events,
                "Voice setup keeps the original parameters and reloads the current bearer")
    expected = bytes.fromhex("2c 11 00 2300")+PEER[::-1]+pack("<3BHHB", 2, 18, 6, 40, 48, 2)
    require(event(pair) == expected, "Completion reflects the owner after voice activation")
    for cpu in pair.both:
        cpu.write(FIRST+116, "I", link)
        cpu.write(FIRST+124, "I", previous)
        cpu.write(complete, "BBB", 0x24, 0, 0)
    notify(pair, link, 9)
    expected = bytes.fromhex("03 0b 00 2400")+PEER[::-1]+b"\0\0"
    require(event(pair) == expected, "SCO completion uses the current voice handle")
    return pair.results()


def compare_switch(elf, app):
    pair, link = connected(elf, app, DecoderPort)
    # Exercise retries during setup and both role handlers after setup.
    for stage, role, result, retries in (
            (0, 0, 3, 0), (0, 0, 3, 2), (2, 1, 3, 0), (4, 0, 2, 0),
            (5, 1, 2, 0), (9, 0, 2, 0), (9, 1, 2, 0), (10, 0, 2, 0), (10, 1, 2, 0)):
        pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
        change, = pair.factory.read(FIRST+132, "I")
        for cpu in pair.both:
            cpu.write(FIRST+40, "BBB", stage, 61, role)
            cpu.write(FIRST+78, "BBI", 0, 1, 1 << 14)
            cpu.write(change+10, "BB", retries, result)
        notify(pair, link, 4)
        if stage < 9 and not role and result != 2 and retries < 2:
            require(event(pair) is None, "Retry without a status event")
            require(pop(pair, link)[0] == 38, "Role switch request")
            continue
        expected = bytes((18, 8, 0 if result == 2 else 53)) + PEER + bytes([role])
        if result == 2:
            require(event(pair) == expected, "Successful role change")
        if stage < 9:
            if role == (result == 2):
                require(event(pair) == b"\x17\6"+PEER, "Pending key request")
            else:
                require(pop(pair, link) == b"\x06\x33", "Accepted switch")
        if result != 2:
            require(event(pair) == expected, "Failed role change")
        require(pair.factory.read(FIRST+132, "I") == (0,), "Switch completed")

    def role_handler(cpu, role):
        if role:
            return cpu.symbols.get("lmp_slave", 0x1E1E152)
        return cpu.symbols.get("lmp_master", 0x1E1EAE0)

    # Both roles clear the resume bit in the shared status word before
    # handing the link back to the appropriate encryption state machine.
    for role, target, step in ((0, "lmp_start_encryption", 43), (1, "lmp_resume_encryption", 52)):
        pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
        change, = pair.factory.read(FIRST+132, "I")
        for cpu in pair.both:
            cpu.write(FIRST+40, "BBB", 9, 61, role)
            cpu.write(FIRST+78, "H", 0x1144)
            cpu.write(change+11, "B", 2)

            def resume(connection, *_, machine=cpu):
                status, = machine.read(connection+78, "H")
                machine.events.append(("resume", connection, status))
                machine.write(connection+42, "B", 1-role)

            cpu.hook(cpu.symbols.get(target, 0x1E1E0EC if role else 0x1E28188), resume)
        notify(pair, link, 4)
        for cpu in pair.both:
            require(("resume", FIRST, 0x1104) in cpu.events, "Clear resume flag before callback")
            require(cpu.read(FIRST+40, "BB") == (9, step), "Next role-specific step")
            require(cpu.read(FIRST+140, "I") == (role_handler(cpu, role),), "New handler")
        require(event(pair) == bytes((18, 8, 0)) + PEER + bytes([1-role]), "Report role after callback")

    # On an established link the event still sees the previous role handler.
    # Complete another role change while the event is being delivered.
    for cpu in pair.both:
        def changed(current, owner, status, _, machine=cpu):
            active, = machine.read(FIRST+140, "I")
            machine.events.append(("role", current, owner, status, active))
            machine.write(FIRST+42, "B", 1-current)

        cpu.hook(cpu.symbols.get("lmp_role_changed", 0x1E1CEBA), changed)
    for role, result in ((0, 2), (1, 2), (1, 3)):
        pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
        change, = pair.factory.read(FIRST+132, "I")
        for cpu in pair.both:
            cpu.write(FIRST+40, "BBB", 10, 0, role)
            cpu.write(FIRST+140, "I", role_handler(cpu, 1-role))
            cpu.write(change+11, "B", result)
        notify(pair, link, 4)
        for cpu in pair.both:
            previous = role_handler(cpu, 1-role)
            status = 0 if result == 2 else 53
            require(("role", role, link, status, previous) in cpu.events,
                    "Notify before selecting the new role handler")
            require(cpu.read(FIRST+140, "I") == (previous,), "Reload role after notification")
        if result != 2:
            require(pair.factory.read(FIRST+88, "H") == (0,), "Release link after failed switch")
    return pair.results()
