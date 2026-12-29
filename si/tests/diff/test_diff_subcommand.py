"""Exercise Switch report 01 over both USB and the Classic ACL channel."""

from itertools import product
from random import Random

from addresses import at, field
from board import CONTROLLER, INPUT, Board, controller
from machine import require
from rumble import BAND_LEVELS
from test_diff_host_init import put
from test_diff_kernel import KernelPair

CUSTOM_REPLIES = (1, 2, 3, 4, 6, 8, 16, 17, 0x21, 0x22, 0x30, 0x38, 0x40, 0x48)
SHARED_WINDOWS = ((CONTROLLER, 6712), *BAND_LEVELS, (INPUT, 80))


class SwitchHost(Board):
    watched = ((CONTROLLER, 6712), (INPUT, 80))
    reply_buffer = None
    pending_changes = ()
    observe = False
    interrupt_length = False
    next_step = None
    delayed_store = None
    accesses = None
    page = None
    page_source = None
    reroute_at = None
    at_handoff = ()

    def record_phase(self, phase):
        self.phases.append((phase, self.load(CONTROLLER, 6712)))
        if self.at_handoff and phase in ("USB ready", "ACL send"):
            for address, value in self.at_handoff:
                self.write(address, "B", value)
            self.at_handoff = ()
        if self.reroute_at == phase:
            self.reroute_at = None
            usb, = self.read(controller("switch_usb"), "B")
            self.write(controller("switch_usb"), "B", 1 - usb)
            self.write(controller("connection_handle"), "B", 0x67)
            self.write(controller("channels.remote_interrupt"), "H", 0x4321)
            self.write(controller("sample_time"), "BB", 0x26, 0x40)
            # Sequence number of the replacement output on the new route.
            self.write(INPUT + (10 if usb else 1), "B", 0x0d)

    def hci_send(self, kind, address, size, port):
        if self.observe and kind == 2:
            self.record_phase("ACL send")
        super().hci_send(kind, address, size, port)

    def find_reply(self):
        """Every reply passes its buffer, which is on the stack, to this function."""
        prepare_output(self, 1, 1)
        self.observe = False
        self.observe_call("switch_reply_input", lambda packet, *_: buffers.append(packet))
        buffers = []
        self.call("switch_subcommand", INPUT, budget=12000)
        self.reply_buffer, = buffers

    def steps_to(self, operation, address):
        """Run the prepared command. Return how many instructions run up to and
        including each read or write of the address."""
        address, found = self.at(address), []
        self.accesses = 0, operation, address, found
        self.call("switch_subcommand", INPUT, budget=12000)
        self.accesses = None
        return found

    def run(self, count):
        if self.accesses is not None:
            step, operation, address, found = self.accesses
            self.watch.take()
            steps = super().run(1)
            step += steps
            if any(kind == operation and start <= address < start + width
                   for kind, start, width, _ in self.watch.take()):
                found.append(step)
            self.accesses = step, operation, address, found
            return steps
        if self.delayed_store is not None:
            delay, address, data = self.delayed_store
            if delay:
                self.delayed_store = delay - 1, address, data
                return super().run(1)
            self.store(address, data)
            self.delayed_store = None
        if self.observe:
            if self.cpu.pc == self.symbols["switch_reply_input"]:
                self.record_phase("input sample")
                if self.page_source:
                    # Reads have already copied the page. Writes still
                    # have to collect the data after the input sample.
                    self.store(self.page_source, b"UPDATED!")
                    self.page_source = None
            steps = super().run(1)
            if self.pending_changes:
                watch, value, dest, replacement = self.pending_changes[0]
                if self.read(watch, "B") == (value,):
                    self.store(dest, replacement)
                    self.pending_changes = self.pending_changes[1:]
            if self.next_step is not None and self.read(self.reply_buffer + 10, "B") == (0x21,):
                # The wired pairing step was sampled before the template copy.
                self.write(INPUT + 11, "B", self.next_step)
                self.next_step = None
            if self.page and self.read(controller("spi_address"), "H") == (self.page,):
                require(self.read(controller("spi_length"), "B") == (0,),
                        "SPI address precedes count")
                # Change the transport and the request once SI has
                # latched the address but before it reads the count.
                self.write(controller("switch_usb"), "B", 1 - self.page_usb)
                self.write(self.page_args, "IB", self.page+8, 8)
                self.page = None
            if not self.phases and self.read(controller("hid_length"), "B") == (49,):
                self.record_phase("length")
                # Another output packet arrives as the current reply is being built.
                self.write(controller("subcommand"), "B", 0x48)
                if self.interrupt_length:
                    self.write(controller("hid_length"), "B", 37)
            if not self.pending and self.read(controller("reply_pending"), "B") == (1,):
                self.record_phase("USB ready")
                self.pending = True
            return steps
        return super().run(count)


class AcknowledgeHost(Board):
    change_command = False

    def run(self, count):
        if not self.change_command:
            return super().run(count)
        steps = super().run(1)
        if self.read(controller("hid_length"), "B") == (49,):
            self.write(controller("subcommand"), "3B", 0x48, 0x5a, 0x60)
            self.write(controller("channels.remote_interrupt"), "H", 0x3344)
            self.change_command = False
        return steps


def prepare_output(cpu, usb, command):
    cpu.store(CONTROLLER, bytes(6712))
    cpu.write(controller("connection_handle"), "B", 0x98)
    cpu.write(controller("channels.remote_interrupt"), "H", 0x2345)
    cpu.write(controller("subcommand"), "BBB", command, 0x15, 0x60)
    cpu.write(controller("switch_usb"), "B", usb)
    cpu.store(INPUT, bytes(80))
    # The ACL sequence and USB command share byte 10 of the workspace.
    start = INPUT if usb else INPUT + 9
    cpu.write(INPUT, "B", 1)
    cpu.write(INPUT + 9, "B", 1)
    cpu.write(start + 1, "B", 2)
    cpu.write(start + 10, "B", command)
    cpu.observe, cpu.pending, cpu.phases = True, False, []
    return start


def compare_handoff(pair):
    # Replace the argument on the same route at the publication boundary.
    # IMU enable can also race a new disconnect request during the USB copy.
    commands = ((3, 0x30, 0x31), (6, 0, 1), (0x30, 1, 4), (0x40, 0, 1))
    for usb, (command, before, after), swap in product((0, 1), commands, (0, 1)):
        if swap:
            before, after = after, before
        for cpu in pair.both:
            start = prepare_output(cpu, usb, command)
            cpu.write(start + 11, "B", before)
            cpu.write(controller("switch_mode"), "B", 0x3f)
            cpu.write(controller("disconnect_pending"), "B", before if command == 0x40 else 1)
            cpu.write(controller("hid_ready"), "B", 1)
            cpu.at_handoff = ((start + 11, after),)
            if command == 0x40:
                cpu.at_handoff += ((controller("disconnect_pending"), after),)
        pair.call("switch_subcommand", INPUT, budget=12000)
        for cpu in pair.both:
            cpu.observe = False
            require(not cpu.at_handoff, "Output replaced at handoff")
        cpu = pair.factory
        require(cpu.phases == pair.rebuilt.phases and cpu.events == pair.rebuilt.events,
                "Switch handoff state and packets")
        phase, shared = cpu.phases[-1]
        require(phase == ("USB ready" if usb else "ACL send"), "Switch reply route")
        disconnect = False
        if command == 3:
            require(shared[field("Controller.switch_mode")] == (0x3f if usb else before),
                    "USB publishes before mode change")
            require(cpu.read(controller("switch_mode"), "B") == (after if usb else before,),
                    "Report mode argument")
            require(shared[field("Controller.report_flags")] ==
                    (0 if usb else 2 if before == 0x30 else 8),
                    "ACL report request at handoff")
        elif command == 6:
            disconnect = not usb and not after
            require(cpu.read(controller("suspend_reply"), "B") == (usb and not after,),
                    "USB suspend after handoff")
            require(cpu.read(controller("wired_requested"), "B") == (disconnect,),
                    "Request wired mode")
        elif command == 0x30:
            require(shared[field("Controller.profile_mask")] == before ==
                    cpu.read(controller("profile_mask"), "B")[0], "Player lights precede handoff")
        else:
            require(shared[field("Controller.imu_enabled")] == before and
                    cpu.read(controller("imu_enabled"), "B") == (1,),
                    "Publish the requested IMU state before forcing it on")
            disconnect = usb and after
        if command in (6, 0x40):
            require(cpu.read(controller("hid_ready"), "B") == (not disconnect,), "HID ready state")
            pending = after if command == 0x40 else 1
            require(cpu.read(controller("disconnect_pending"), "B") ==
                    (0 if disconnect else pending,),
                    "Clear the disconnect request only when consumed")
        ports = [port for kind, port, _ in cpu.events if kind == "hci"]
        require(ports == ([] if usb else [2]) + ([1] if disconnect else []),
                "Reply precedes any disconnect")
        packets = [data for kind, port, data in cpu.events if (kind, port) == ("hci", 1)]
        require(packets == ([bytes.fromhex("06 04 03 98 00 13")] if disconnect else []),
                "Disconnect the active handle after handoff")


def compare_routes(pair):
    # Replace the active link while a report is being constructed. Pairing
    # selects a route after publishing its length. SPI selects it even earlier.
    # Get player lights and GPIO read have no SI handler. Include an
    # unassigned ID to check the fallback uses the same command sample.
    commands = (*CUSTOM_REPLIES, 0x31, 0x52, 0x5a)
    for usb, command, phase in product((0, 1), commands, ("length", "input sample", "handoff")):
        for cpu in pair.both:
            start = prepare_output(cpu, usb, command)
            if command in (16, 17):
                cpu.write(start + 11, "IB", 0x6010, 8)
            elif command == 1:
                cpu.write(INPUT + 11, "B", 3)
            cpu.reroute_at = ("USB ready" if usb else "ACL send") if phase == "handoff" else phase
        pair.call("switch_subcommand", INPUT, budget=12000)
        for cpu in pair.both:
            cpu.observe = False
            require(cpu.reroute_at is None, f"Handoff at {phase}")
        cpu = pair.factory
        require(cpu.phases == pair.rebuilt.phases, "Subcommand state during link change")
        early = phase == "length"
        selects_late = command not in (1, 16, 17)
        switched = (early and command not in (16, 17)) or (phase == "input sample" and selects_late)
        wired = 1 - usb if switched else usb
        require(cpu.read(controller("reply_pending"), "B") == (wired,), "USB mailbox selection")
        packets = [p for kind, port, p in cpu.events if (kind, port) == ("hci", 2)]
        require(len(packets) == 1 - wired, "ACL send count after route change")
        if wired:
            reply = cpu.load(controller("report_work"), 49)
        else:
            header = packets[0][:9]
            require((header[0], header[6:8]) ==
                    ((0x67, b"\x21\x43") if early else (0x98, b"\x45\x23")), "Latched ACL header")
            reply = packets[0][9:]
        require(reply[1:3] == (b"\x26\x40" if early else b"\x15\x60"),
                "Reply timestamp and battery")
        expected = command if command in CUSTOM_REPLIES else 0x48
        require(reply[14] == expected, "Pending command sample")
        # Some handlers consume the rumble prefix after handing off their reply.
        rumble = command in (3, 16, 0x21, 0x22, 0x30, 0x40, 0x48)
        require(cpu.read(controller("switch_rumble.sequence"), "B") == (0x0d if rumble else 0,),
                "Rumble route")


def compare_addresses(pair):
    # Replace each address after its first byte reaches the destination.
    # Pairing and device info traverse the same local address in opposite orders.
    for usb, command in ((1, 1), (1, 2), (0, 2)):
        pairing = command == 1
        offset = 16 if pairing else 19
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(controller("subcommand"), "B", command)
            cpu.write(controller("switch_usb"), "B", usb)
            cpu.store(controller("local_address"), b"ABCDEF")
            cpu.store(INPUT, bytes(80))
            start = INPUT if usb else INPUT + 9
            cpu.write(start, "B", 1)
            cpu.write(start + 10, "BB", command, 1)
            cpu.store(start + 12, b"PEER12")
            cpu.observe, cpu.pending, cpu.phases = True, False, []
            first = cpu.reply_buffer + 10 + offset
            cpu.write(first, "B", 0)
            cpu.pending_changes = [(first, ord("A" if pairing else "F"),
                                    controller("local_address"), b"123456")]
            if pairing:
                cpu.pending_changes.append((controller("peer_address[5]"), ord("P"), start + 12,
                                            b"UVWXYZ"))

        pair.call("switch_subcommand", INPUT, budget=12000)
        for cpu in pair.both:
            cpu.observe = False
            require(not cpu.pending_changes, "All address changes fired")
            if usb:
                reply = cpu.load(controller("report_work"), 49)
            else:
                reply, = (p[9:] for k, ch, p in cpu.events if (k, ch) == ("hci", 2))
            require(reply[offset:offset + 6] == (b"A23456" if pairing else b"F54321"),
                    "Local address byte order")
            if pairing:
                require(cpu.load(controller("peer_address"), 6) == b"ZYXWVP",
                        "Peer stored last byte first")


def compare_mode_writes(pair):
    # The endpoint can publish another mode after its reply. The Bluetooth
    # task can reassert HID readiness following disconnect. Inject each
    # change on either side of the SI store that competes with it.
    for usb, command, argument, address, value, replacement in (
            (1, 3, 0x30, controller("switch_mode"), 0x30, 0x31),
            (0, 6, 0, controller("hid_ready"), 0, 1)):
        def prepare(cpu):
            start = prepare_output(cpu, usb, command)
            cpu.observe = False
            cpu.write(start + 11, "B", argument)
            cpu.write(controller("disconnect_pending"), "B", 1)
            cpu.write(address, "B", replacement)

        for before in (True, False):
            for cpu in pair.both:
                prepare(cpu)
                publication, = cpu.steps_to("write", address)
                prepare(cpu)
                cpu.delayed_store = publication - before, address, bytes((replacement,))
            pair.call("switch_subcommand", INPUT, budget=12000)
            for cpu in pair.both:
                require(cpu.delayed_store is None, "Injected mode change")
                require(cpu.read(address, "B") == (value if before else replacement,),
                        f"Command {command} publishes its mode")


def compare_button_sample(pair):
    # On wired confirmation the first mismatch determines when SI samples buttons.
    paths = [(0, 3, b"\x30"), (1, 3, b"\x30"), (1, 1, b"\x03"), (1, 1, b"\x04ABCDEF")]
    for i in range(6):
        address = bytearray(b"ABCDEF")
        address[i] = ord("X")
        paths.append((1, 1, b"\x04" + address))
    for usb, command, data in paths:
        def prepare(cpu):
            start = prepare_output(cpu, usb, command)
            cpu.observe = False
            cpu.store(start + 11, data)
            cpu.store(controller("peer_address"), b"FEDCBA")
            cpu.write(controller("switch_input"), "B", 0x43)

        for before in (True, False):
            for cpu in pair.both:
                prepare(cpu)
                sample, = cpu.steps_to("read", controller("switch_input"))
                prepare(cpu)
                cpu.delayed_store = sample - before, controller("switch_input"), b"\x31"
            pair.call("switch_subcommand", INPUT, budget=12000)
            for cpu in pair.both:
                require(cpu.delayed_store is None, "Replaced the live buttons")
                if usb:
                    reply = cpu.load(controller("report_work"), 49)
                else:
                    reply, = (p[9:] for k, ch, p in cpu.events if (k, ch) == ("hci", 2))
                require(reply[3] == (0x31 if before else 0x43),
                        f"Button sample for command {command}, data {data!r}")


def compare_peer_reads(pair):
    # Each pair of loads takes the offered byte, then the corresponding
    # peer byte in reverse order. Distinguish both sides of each read.
    def prepare(cpu):
        start = prepare_output(cpu, 1, 1)
        cpu.observe = False
        cpu.store(start + 11, b"\x04ABCDEF")
        cpu.store(controller("peer_address"), b"FEDCBA")

    for i in range(6):
        for address in (INPUT + 12 + i, controller("peer_address[5]") - i):
            for restart in (True, False):
                for cpu in pair.both:
                    prepare(cpu)
                    sample = cpu.steps_to("read", address)[0]
                    prepare(cpu)
                    cpu.delayed_store = sample - restart, address, b"X"
                pair.call("switch_subcommand", INPUT, budget=12000)
                for cpu in pair.both:
                    require(cpu.delayed_store is None, "Replaced the address byte")
                    require(cpu.read(controller("report_work") + 15, "B") == (1 if restart else 3,),
                            f"Comparison of byte {i}")
                    if restart:
                        require(cpu.load(controller("peer_address"), 6) ==
                                cpu.load(INPUT + 12, 6)[::-1],
                                "Restart copied the current address")


def compare_mcu_rumble(pair):
    # After sending the ACL response, SI rereads the rumble prefix from the
    # pending output. Replace its sequence byte on either side of that read.
    for command, args in ((0x21, b"\x21\x00\x04"), (0x22, b"\x01")):
        def prepare(cpu):
            start = prepare_output(cpu, 0, command)
            cpu.observe = False
            cpu.write(controller("switch_mode"), "B", 0x31)
            cpu.store(start + 11, args)
            return start + 1

        for before in (True, False):
            for cpu in pair.both:
                sample = cpu.steps_to("read", prepare(cpu))[-1]
                cpu.delayed_store = sample - before, prepare(cpu), b"\x0d"
            pair.call("switch_subcommand", INPUT, budget=12000)
            for cpu in pair.both:
                require(cpu.delayed_store is None, "Replaced the output sequence")
                require(cpu.read(controller("switch_rumble.sequence"), "B") ==
                        (0x0d if before else 2,),
                        f"Rumble sequence sample for MCU command {command:#x}")


def compare_pairing_peer(pair):
    # Wired step 2 samples the two peer bytes one after the other. Neither
    # address in the last four trials contains the complete vendor marker.
    peer = controller("peer_address")
    for byte, after, initial, replacement, vendor in (
            (0, False, b"AB", b"\x55\xaa", True),
            (0, False, b"\x55\xaa", b"AB", False),
            (0, False, b"\x55B", b"A\xaa", False),
            (0, True, b"\x55B", b"A\xaa", True),
            (1, False, b"\x55B", b"A\xaa", True),
            (1, True, b"\x55B", b"A\xaa", False)):
        def prepare(cpu, address):
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(controller("subcommand"), "B", 1)
            cpu.write(controller("switch_usb"), "B", 1)
            cpu.store(peer, address)
            cpu.store(INPUT, bytes(80))
            cpu.write(INPUT, "B", 1)
            cpu.write(INPUT + 10, "BB", 1, 2)

        for cpu in pair.both:
            # The second byte is read only after the first one has matched.
            prepare(cpu, b"\x55\xaa")
            sample = cpu.steps_to("read", peer + byte)[0]
            prepare(cpu, initial)
            cpu.delayed_store = sample - (not after), peer, replacement
        pair.call("switch_subcommand", INPUT, budget=12000)
        for cpu in pair.both:
            require(cpu.delayed_store is None, "Updated the pairing peer")
            require(cpu.read(controller("flags"), "I") == (int(vendor) << 15,),
                    f"Peer prefix changed {'after' if after else 'before'} byte {byte}")


def compare_mcu_status(pair):
    # Mode 4 publishes the new MCU mode before reading a live status
    # prefix. Change that prefix again after each of its eight bytes.
    for count in range(1, 9):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(controller("subcommand"), "B", 0x21)
            cpu.store(INPUT, bytes(80))
            cpu.write(INPUT + 9, "B", 1)
            cpu.write(INPUT + 19, "4B", 0x21, 0x21, 0, 4)
            cpu.observe, cpu.pending, cpu.phases = True, False, []
            status = controller("mcu")
            output = cpu.reply_buffer + 25
            cpu.store(output, bytes(8))
            cpu.pending_changes = [
                (controller("mcu_mode"), 4, status, b"ABCDEFGH!"),
                (output + count - 1, ord("A") + count - 1, status, b"12345678!"),
            ]
        pair.call("switch_subcommand", INPUT, budget=12000)
        for cpu in pair.both:
            cpu.observe = False
            require(not cpu.pending_changes, "MCU mode and status updates")
            reply, = (p[9:] for k, ch, p in cpu.events if (k, ch) == ("hci", 2))
            require(reply[15:24] == b"ABCDEFGH"[:count] + b"12345678"[count:] + b"\0",
                    f"MCU status sample after byte {count}: {reply[15:24].hex()}")


def test_subcommand(elf, app):
    pair = KernelPair(elf, app, SHARED_WINDOWS, SwitchHost)
    for cpu in pair.both:
        cpu.find_reply()
    compare_routes(pair)
    compare_handoff(pair)
    compare_mode_writes(pair)
    compare_addresses(pair)
    compare_button_sample(pair)
    compare_peer_reads(pair)
    compare_mcu_rumble(pair)
    compare_pairing_peer(pair)
    compare_mcu_status(pair)
    rng = Random(0x1E05E4E)

    def submit(usb, command, args, *, peer=None, extended=False, pending=False,
               observe=False, interrupt_length=False, page=None, next_step=None):
        state = bytearray(rng.randbytes(6712))
        put(state, switch_mode=0x31 if extended else 0x30, subcommand=command,
            disconnect_pending=pending, charge_active=rng.randrange(2), switch_usb=usb,
            reply_pending=0, charge_status=rng.choice((0, 1, 4)),
            **{"rumble_override.active": 0})
        if command == 1:
            put(state, profile_dirty=0)
        if peer is not None:
            put(state, peer_address=bytes(peer))
        if observe:
            put(state, hid_length=0)
        if page:
            put(state, spi_address=0, spi_length=0)
            window = "switch_user" if page >= 0x8000 else "switch_factory"
            location = controller(window) + (page & 0xff)
            parameters = INPUT + (11 if usb else 20)
        frame = bytearray(rng.randbytes(80))
        view = memoryview(frame)[0 if usb else 9:]
        view[0], view[10] = 1, command
        view[11:11+len(args)] = args
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.store(INPUT, frame)
            cpu.observe, cpu.pending, cpu.phases = observe, False, []
            cpu.interrupt_length = interrupt_length
            cpu.next_step = next_step
            if next_step is not None:
                cpu.write(cpu.reply_buffer + 10, "B", 0)
            cpu.page = page
            if page:
                cpu.page_usb, cpu.page_args = usb, parameters
                cpu.page_source = location if command == 16 else parameters + 5
                cpu.store(cpu.page_source, b"ORIGINAL")
        try:
            pair.call("switch_subcommand", INPUT, budget=12000)
            a, b = pair.both
            if observe:
                for cpu in pair.both:
                    cpu.observe = False
                    require(cpu.next_step is None, "Wired pairing template copied")
                require([phase for phase, _ in a.phases] ==
                        ["length", "input sample", "USB ready" if usb else "ACL send"],
                        "Reply publication order")
                require(a.phases == b.phases, "Subcommand state during publication")
                if interrupt_length:
                    require(a.phases[1][1][field("Controller.hid_length")] == (37 if usb else 49),
                            "ACL pairing restores the payload length before sampling")
            require(a.events == b.events, f"HCI packets {a.events} != {b.events}")
        except AssertionError as error:
            raise AssertionError(f"USB {usb}, command {command:#x}, "
                                 f"data {args.hex()}: {error}") from error
        packets = [packet[9:] for kind, channel, packet in a.events
                   if (kind, channel) == ("hci", 2)]
        if command == 0x43:
            require(not packets and a.read(controller("reply_pending"), "B") == (0,),
                    "Ignored IMU read")
            return
        if usb:
            require(not packets and a.read(controller("reply_pending"), "B") == (1,),
                    "Pending USB reply")
            reply = a.load(controller("report_work"), 49)
        else:
            require(len(packets) == 1, "One ACL reply")
            reply, = packets
        require(len(reply) == 49 and reply[0] == 0x21 and reply[14] == command, "Subcommand echo")
        if page:
            require(a.read(controller("spi_address"), "H") == (page,) and
                    a.read(controller("spi_length"), "B") == (8,),
                    "Separate SPI address and count samples")
            if command == 16:
                require(reply[20:28] == b"ORIGINAL", "SPI read precedes input sample")
            else:
                require(a.load(location, 8) == b"UPDATED!", "SPI write follows input sample")
        if command == 1:
            dirty = int(usb and args[0] == 2)
            require(a.read(controller("profile_dirty"), "B") == (dirty,),
                    "Only wired pairing step 2 marks the profile dirty")
        if command == 0x22:
            mode = state[field("Controller.report_mode")]
            flags = state[field("Controller.report_flags")]
            if not usb and args[0] == 0:
                mode = 0
            if not usb and args[0] == 1 and extended:
                mode, flags = 1, flags | 1
            require(a.read(controller("report_mode"), "B") == (mode,) and
                    a.read(controller("report_flags"), "B") == (flags,),
                    "MCU resume requires an extended wireless report")
        if command == 0x40:
            require(a.read(controller("imu_enabled"), "B") == (1,), "IMU forced on")
        return reply

    for usb, command in product((0, 1), range(256)):
        reply = submit(usb, command, bytes((0x10, 0x60, 0, 0, 12)))
        if command not in CUSTOM_REPLIES and command != 0x43:
            require(reply[13:16] == bytes((0x80, command, 3)), "Generic acknowledgement")
    for usb, code, arg, pending, extended in product(
            (0, 1), (3, 6, 0x21, 0x22, 0x30, 0x40, 0x48),
            (0, 1, 2, 0x21, 0x30, 0x31, 0x3f, 0xff), (0, 1), (0, 1)):
        submit(usb, code, bytes((arg, 0, 4)), pending=pending, extended=extended)
    for usb, step, matching in product((0, 1), range(6), (0, 1)):
        address = rng.randbytes(6)
        reply = submit(usb, 1, bytes((step,)) + address, peer=address[::-1] if matching else None)
        expected = 3
        if usb and (step == 1 or (step == 4 and not matching)):
            expected = 1
            require(reply[25:39] == b"Pro Controller", "Wired pairing name")
        elif usb and step == 2:
            expected = 2
        require(reply[13:16] == bytes((0x81, 1, expected)), "Pairing step")
    # Confirmation compares the wire address against the stored peer
    # in reverse. A mismatch at any byte restarts address exchange.
    address = b"ABCDEF"
    for position in range(len(address)):
        peer = bytearray(address[::-1])
        peer[-1 - position] ^= 1
        reply = submit(1, 1, b"\x04" + address, peer=peer)
        require(reply[15] == 1 and
                pair.factory.load(controller("peer_address"), 6) == address[::-1],
                f"Pairing restart at peer address byte {position}")

    for step, replacement in ((2, 3), (3, 2)):
        reply = submit(1, 1, bytes((step,)), observe=True, next_step=replacement)
        require(reply[15] == step, "Wired pairing keeps the sampled step through the reply copy")

    for usb, command, (addr, size) in product((0, 1), (16, 17),
            ((0, 1), (0x5fff, 1), (0x6000, 24), (0x6020, 24), (0x603d, 18),
             (0x6050, 13), (0x60a8, 24), (0x60a9, 1), (0x60bf, 1), (0x60c0, 1),
             (0x8000, 29), (0x8010, 22), (0x8028, 24), (0x803f, 1), (0x8040, 1))):
        header = addr.to_bytes(4, "little") + bytes((size,))
        reply = submit(usb, command, header + rng.randbytes(size))
        if command == 16 and reply[13] == 0x90:
            require(reply[15:20] == header, "SPI address and length")

    for usb, code in product((0, 1), CUSTOM_REPLIES):
        args = bytes((0x31,))
        if code in (16, 17):
            args = bytes((0x31, 0x60, 0, 0, 8)) + rng.randbytes(8)
        elif code == 0x21:
            args = bytes((0x21, 0, 4))
        submit(usb, code, args, observe=True)

    for usb, code, page in product((0, 1), (16, 17), (0x6020, 0x6040, 0x8010, 0x8028)):
        args = page.to_bytes(4, "little") + bytes((12,)) + bytes(12)
        submit(usb, code, args, observe=True, page=page)

    # Replace the SPI request on successive instruction boundaries.
    # Both addresses and both possible mixed values are valid pages.
    for usb, command in product((0, 1), (16, 17)):
        for cpu in pair.both:
            cpu.page_args = INPUT + (11 if usb else 20)
            observed = []
            for delay in range(64):
                cpu.store(CONTROLLER, bytes(6712))
                cpu.write(controller("subcommand"), "B", command)
                cpu.write(controller("switch_usb"), "B", usb)
                cpu.store(INPUT, bytes(80))
                cpu.write(cpu.page_args - 11, "B", 1)
                cpu.write(cpu.page_args - 1, "BIB", command, 0x6010, 8)
                cpu.delayed_store = delay, cpu.page_args, b"\x20\x80"
                cpu.call("switch_subcommand", INPUT, budget=12000)
                address, = cpu.read(controller("spi_address"), "H")
                if not observed or observed[-1] != address:
                    observed.append(address)
                if address == 0x6010:
                    break
            require(observed == [0x8020, 0x8010, 0x6010],
                    "SPI address sampled low byte first")
        pair.counts["SPI address sampling"] += 1

    # An interrupt can publish a different payload length right after
    # pairing starts. Only the ACL path sets it again for the HID header.
    for usb, step in product((0, 1), (1, 3, 4, 0xff)):
        submit(usb, 1, bytes((step,)) + rng.randbytes(6), observe=True, interrupt_length=True)

    return pair.results()


def test_acknowledge(elf, app):
    pair = KernelPair(elf, app, SHARED_WINDOWS, AcknowledgeHost)
    # The protocol task can update the pending command when the reply
    # length is published. Both routes read its value later.
    for usb, charging, status in product((0, 1), (0, 1), (0, 1, 4, 0x104)):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(controller("connection_handle"), "B", 0x97)
            cpu.write(controller("subcommand"), "B", 3)
            cpu.write(controller("charge_active"), "B", charging)
            cpu.write(controller("charge_status"), "I", status)
            cpu.write(controller("switch_usb"), "B", usb)
            cpu.change_command = True
        pair.call("switch_acknowledge")
        for cpu in pair.both:
            require(not cpu.change_command, "Acknowledgement length was published")
            if usb:
                require(not cpu.events and cpu.read(controller("reply_pending"), "B") == (1,),
                        "USB reply pending")
                reply = cpu.load(controller("report_work"), 49)
            else:
                ((kind, channel, frame),) = cpu.events
                require((kind, channel) == ("hci", 2) and len(frame) == 58 and
                        frame[:9] == bytes.fromhex("97 20 36 00 32 00 44 33 a1"),
                        "ACL reply channel")
                reply = frame[9:]
            battery = 0x70 if charging and status != 4 else 0x60
            require(reply[:3] == bytes((0x21, 0x5a, battery)) and reply[4] == charging << 7,
                    "Acknowledgement battery and charging state")
            require(reply[13:16] == bytes((0x80, 0x48, 3)),
                    "Acknowledgement samples the pending command")
    return pair.results()
