"""Feed H4 events to the real host task on each PI32v2 CPU."""

from itertools import product
from random import Random
from struct import pack, pack_into

from addresses import at, field, size
from board import CONTROLLER, controller
from kernel import LOCK_DEPTH, check_assert_halt
from machine import RETURN, require
from memory import Stacks
from test_diff_host_init import Host, HOST, STATE, put
from test_diff_kernel import KernelPair
from test_diff_le import variables
from test_diff_le_acl import HISTORY, HISTORY_SIZE, PEER, SECURITY
from test_diff_tasks import boot

EVENT, ACL, START, STOP = 0x400001, 0x400002, 0x400004, 0x400005
POOL, PACKET = 0x18400, 0x18C00
HOST_SIZE = size("HciHost")
ARENA_OWNER, POOL_OWNER, ACTIVE_HOST = (HOST + i*HOST_SIZE for i in (1, 2, 3))
SECOND_POOL = 0x1A000
HOST_STACK_TOP = 0x21000
PIN_REPLY, PIN_TAIL = b"\x0d\x04\x17", b"uart\0plnk\0\0\x01"
DISCONNECT = (controller("wireless_selected"), controller("disconnect_pending"),
              controller("wired_requested"))


def start_host(machine):
    wait = machine.symbols["task_wait"]
    stops = (wait, wait+0x2000000)
    for pc in stops:
        machine.cpu.add_breakpoint(pc)
    machine.cpu.set_reg("sp", HOST_STACK_TOP)
    machine.cpu.set_reg("rets", RETURN)
    machine.cpu.pc = machine.symbols["host_task"]
    machine.terminated = False
    machine.resume(machine.cpu.pc, 2000, stops)
    return stops


class HostTask(Host):
    watch_disconnect = None
    toggle_retry = False
    observe_pair = None

    def observe_publication(self, address):
        self.write(address, "BB", 0, 0)
        self.observe_pair = address
        self.publication = []

    handoff = False
    next_address = None
    advance_handle = False
    reply_address = None

    def run(self, count):
        if self.watch_disconnect is None and not self.handoff and self.observe_pair is None:
            return super().run(count)
        steps = super().run(1)
        if self.observe_pair is not None:
            state = self.read(self.observe_pair, "BB")
            if not self.publication or self.publication[-1] != state:
                self.publication.append(state)
            if state[1]:
                self.observe_pair = None
        if self.watch_disconnect is not None:
            if self.cpu.pc == self.symbols["host_resume_advertising"]:
                self.disconnect_trace = self.watch_disconnect
                self.watch_disconnect = None
            else:
                state = tuple(self.load(flag, 1)[0] for flag in DISCONNECT)
                if not self.watch_disconnect or self.watch_disconnect[-1] != state:
                    self.watch_disconnect.append(state)
                    if self.toggle_retry and state[2] == 1:
                        flags, = self.read(controller("flags"), "I")
                        self.write(controller("flags"), "I", flags ^ (1 << 29))
                        self.toggle_retry = False
        if self.handoff and self.cpu.pc == self.symbols["lbuf_init"]:
            require(self.cpu.r[:2] == [SECOND_POOL, 512],
                    "Live arena after clearing the first pool")
            self.write(controller("host"), "I", ACTIVE_HOST)
            self.handoff = False
        return steps

    def fill(self, dst, value, size, unused):
        result = super().fill(dst, value, size, unused)
        # Address resolution zeroes the input block after sampling a peer.
        if self.next_address is not None and size == 16 and not value:
            self.store(controller("peer_address"), self.next_address)
            self.next_address = None
        if self.handoff and dst == POOL:
            require((value, size) == (0, 2048), "Clear the allocated host arena")
            require(self.read(ARENA_OWNER, "I") == (POOL,), "Arena published to the new host")
            self.write(controller("host"), "I", POOL_OWNER)
        return result

    def launch(self, acl_only=False):
        self.cpu.set_reg("icfg", 0x300)  # Tasks run with interrupts enabled.
        self.write(at("hci_transport"), "I", self.symbols["h4_controller"])
        self.hook("malloc", self.allocate)
        self.hook("controller_route_acl", self.acl)
        if acl_only:
            self.hook("classic_release_acl",
                      lambda pointer, *_: self.event("classic release", pointer))
            self.hook("le_release_acl",
                      lambda pointer, *_: self.event("le release", pointer))
        else:
            self.hook("le_hold_connection",
                      lambda handle, *_: self.event("hold", handle))
            self.hook("semaphore_post",
                      lambda pointer, *_: self.event("signal", pointer))
        self.stops = start_host(self)

    def allocate(self, size, *_):
        if self.handoff and size == 2048:
            require(self.load(HOST, HOST_SIZE) == bytes(HOST_SIZE),
                    "New host cleared before allocating its arena")
            self.write(controller("host"), "I", ARENA_OWNER)
        self.event("allocate", size)
        return {HOST_SIZE: HOST, 2048: POOL}[size]

    def acl(self, data, size, *_):
        self.event("acl", self.load(data, size))
        if self.advance_handle:
            if self.reply_address is None:
                self.reply_address = data
            require(data == self.reply_address, "One workspace for the four SMP packets")
            handle, = self.read(controller("le_handle"), "H")
            self.write(controller("le_handle"), "H", handle + 0x101)

    def emit(self, sender, *args):
        # Give the controller its own stack and preserve the waiting task.
        cpu = self.cpu
        regs = list(cpu.r)
        pc, stack, ret = cpu.pc, cpu.get_reg("sp"), cpu.get_reg("rets")
        self.call(sender, *args)
        require(self.events == [("post", b"btstack", EVENT, 0, 0)], "H4 host notification")
        cpu.pc = pc
        for i, value in enumerate(regs):
            cpu.set_reg(i, value)
        cpu.set_reg("sp", stack)
        cpu.set_reg("rets", ret)

    def deliver(self, code, result=13, argument=0, length=0):
        self.events.clear()
        cpu = self.cpu
        require(cpu.pc in self.stops, "Host mailbox wait")
        self.write(cpu.r[0], "III", code, argument, length)
        cpu.set_reg(0, result)
        cpu.pc = cpu.get_reg("rets")
        self.resume(cpu.pc, 250000, self.stops)
        require(cpu.pc in self.stops, "Host stop point")


class AclHost(HostTask):
    history_prefix = b""
    history = None

    def record_read(self, key, dst, size, unused):
        require((key, size) == (HISTORY, HISTORY_SIZE), "Nested ACL history read")
        self.history = dst
        self.event("read", key, size)
        if self.history_prefix:
            self.store(dst, self.history_prefix)
        return len(self.history_prefix)

    def record_write(self, key, src, size, unused):
        require((key, size) == (HISTORY, HISTORY_SIZE), "Nested ACL history write")
        require(src == self.history, "In-place LE history update")
        self.event("write", key, self.load(src, size))
        return size


class EventHost(HostTask):
    fail_size = None
    peer_comparisons = None
    handoffs = None

    def event(self, *fields):
        if self.factory and fields[0] == "hci" and fields[2].startswith(PIN_REPLY):
            # The PIN has four digits in a field of sixteen. The factory sends
            # the strings that follow it in flash, and this image zeros.
            require(fields[2].endswith(PIN_TAIL), "Factory PIN field")
            fields = *fields[:2], fields[2].removesuffix(PIN_TAIL) + bytes(len(PIN_TAIL))
        super().event(*fields)
        if self.handoffs:
            for address, value in self.handoffs.pop(fields, ()):
                self.write(address, "B", value)

    def compare(self, left, right, size, unused):
        if self.peer_comparisons is not None and size == 3:
            # These are distinct three-octet snapshots in the host frame.
            require(all(self.cpu.get_reg("sp") <= side < HOST_STACK_TOP for side in (left, right))
                    and abs(left-right) >= size, "Peer lookup comparison buffers")
            self.peer_comparisons += 1
        return super().compare(left, right, size, unused)

    def allocate(self, size, *_):
        pointer = super().allocate(size)
        return 0 if self.fail_size == size else pointer

    def reject_pool(self, memory, size, *_):
        self.event("pool", memory, size)
        return 0


def test_host(elf, app):
    pair = KernelPair(elf, app, (
        (CONTROLLER, 5924), (at("runtime", "jiffies"), 8), (at("board", "pairing"), 1),
        (HOST, 4*HOST_SIZE),
        *variables("hci_info", "advertising", "le_suggested_tx_octets", "le_suggested_tx_time",
                   "le_initial_tx_octets", "le_initial_tx_time"),
        (POOL, 2048), (SECOND_POOL, 512)), EventHost)
    rng = Random(0x1E1311C)
    for cpu in pair.both:
        cpu.launch()

    def deliver(code, result=13, argument=0):
        for cpu in pair.both:
            cpu.deliver(code, result, argument)
        pair.check("host_task")
        a, b = pair.both
        require(a.events == b.events, f"Host effects {a.events} != {b.events}")
        return a.events

    def event(code, data):
        packet = bytes([code, len(data)])+data
        for cpu in pair.both:
            cpu.store(PACKET, packet)
            cpu.emit("transport_send", 4, PACKET, len(packet))
        return deliver(EVENT)

    require(not deliver(START, 22) and not deliver(0x400003), "Ignore empty and unused messages")
    reset = ("hci", 1, b"\x03\x0c\0")
    require(deliver(START) == [("allocate", HOST_SIZE), ("allocate", 2048), reset],
            "Host pool and reset")
    require(deliver(START) == [reset], "Restart without allocating")
    for _ in range(15):
        event(14, bytes([1, 3, 12, 0]))
    require(pair.factory.read(HOST+STATE, "BB") == (2, 36), "Sequence completed")
    require(deliver(STOP, argument=PACKET) == [("signal", PACKET), ("delay", 10000)], "Suspend")

    def configure(mode=18, request=17, handle=48, flags=0, connect=0):
        state = bytearray(rng.randbytes(5924))
        put(state, name_size=21, connection_handle=handle, mode=mode, mode_request=request,
            le_handle=80, flags=flags, host=HOST, **{"flashplay.connect": connect})
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)

    for mode, request, active, marker, status in product(
            (15, 18, 19, 20), (1, 17), (0, 1), (0, 1, 2), (0, 4)):
        configure(mode, request, flags=active << 19)
        data = bytearray(rng.randbytes(11))
        data[:3] = bytes([status, 48, 0])
        if marker == 1:
            for cpu in pair.both:
                cpu.store(controller("link_key"), b"\1\1")
        elif marker == 2:
            data[7:9] = b"\xaa\x55"
        sdp = pair.factory.load(controller("channels.local_sdp"), 4)
        event(3, data)
        if request == 17 and not status and marker:
            require(pair.factory.read(controller("channels"), "H") == (0x40,) and
                    pair.factory.load(controller("channels.local_sdp"), 4) == sdp,
                    "Direct HID control CID")
        event(6, data[:3])
        event(8, data[:4])
        if request == 17:
            require(pair.factory.read(controller("channels"), "H") == (0x40,) and
                    pair.factory.load(controller("channels.local_sdp"), 4) == sdp,
                    "HID control after encryption")
    # Connection Complete chooses the incoming or outgoing sequence once.
    # Each subsequent HCI command uses the live handle. The outgoing path
    # checks the mode after six ticks and the pending flag after two more.
    complete = pack("<BH6sBB", 0, 48, b"ABCDEF", 1, 0)
    packet_type = ("hci", 1, pack("<HBHH", 0x040f, 4, 48, 0x3318))
    configure(mode=19, request=1)
    for cpu in pair.both:
        cpu.handoffs = {packet_type: ((controller("connection_handle"), 50),
                                      (controller("mode"), 18))}
    policy = ("hci", 1, pack("<HBHH", 0x080d, 4, 50, 5))
    require(event(3, complete) == [packet_type, policy], "Incoming policy after HCI delivery")

    for pending in (0, 1):
        configure(mode=18, request=17)
        for cpu in pair.both:
            cpu.write(controller("link_pending"), "B", 1-pending)
            cpu.handoffs = {
                ("delay", 1): ((controller("mode_request"), 1),),
                ("delay", 6): ((controller("connection_handle"), 51),
                               (controller("mode"), 19)),
                ("delay", 2): ((controller("connection_handle"), 52),
                               (controller("link_pending"), pending)),
            }
        policy = ("hci", 1, pack("<HBHH", 0x080d, 4, 51, 15))
        expected = [("delay", 1), ("delay", 6), policy, ("delay", 2)]
        if pending:
            expected.append(("hci", 1, pack("<HBH", 0x0411, 2, 52)))
        require(event(3, complete) == expected and all(not cpu.handoffs for cpu in pair.both),
                "Outgoing policy and pending request after task delays")

    for code in (4, 22, 23, 24, 49, 51, 255):
        for last in (0, 1):
            configure()
            event(code, rng.randbytes(9) + bytes([last]) + rng.randbytes(13))
    for reason, handle, flags in product((8, 19, 20, 21, 22, 34, 255), (48, 80),
                                         (0, 128, 1 << 19, 1 << 20, 1 << 29)):
        configure(flags=flags)
        event(5, pack("<BHB", 0, handle, reason))
    # MODE_CHANGE always queues a report, including failed transitions.
    # Only successful Switch sniff entries change the report cadence.
    sniff = 1 << 13
    bands = ((0, 1), (8, 1), (9, 1), (15, 1), (16, 2), (17, 4),
             (23, 4), (24, 4), (25, 5), (256, 5), (0xffff, 5))
    for mode, status, policy, (interval, ticks) in product(
            (18, 19), (0, 1), (0, 1, 2, 3), bands):
        configure(mode)
        flags = 0x5a5a000f | (sniff if policy != 2 else 0)
        for cpu in pair.both:
            cpu.write(controller("report_interval"), "B", 7)
            cpu.write(controller("report_delay"), "B", 9)
            cpu.write(controller("report_flags"), "I", flags)
            cpu.write(controller("report_pending"), "B", 0)
        # The Classic encoder always reports success. Feed the other
        # status directly through H4 to cover the host's failure path.
        if status:
            event(20, pack("<BHBH", status, 48, policy, interval))
        else:
            for cpu in pair.both:
                cpu.emit("mode_change", policy, 48, interval)
            deliver(EVENT)
        if not status and policy == 2:
            flags |= sniff
        elif not status and policy == 0:
            flags &= ~sniff
        expected = ticks if not status and mode == 18 and policy == 2 else 7
        require(pair.factory.read(controller("report_interval"), "B") == (expected,),
                "Switch sniff interval")
        require(pair.factory.read(controller("report_flags"), "I") == (flags,), "Host sniff flag")
        require(pair.factory.read(controller("report_pending"), "B") == (1,) and
                pair.factory.read(controller("report_delay"), "B") == (0,),
                "Report after mode change")
    # Both workers encode Number Of Completed Packets as 1H2. Classic
    # credits one packet per event. LE subtracts the low count octet.
    for handle, count, outstanding in product((48, 49, 80), (0, 1, 23, 256, 257), (0, 2)):
        configure()
        for cpu in pair.both:
            cpu.write(controller("le_outstanding"), "B", outstanding)
            cpu.write(controller("outstanding"), "B", outstanding)
            cpu.write(controller("acl_completed"), "I", 7)
            cpu.store(PACKET, b"1H2\0")
            if handle == 80:
                cpu.emit("hci_event", 19, PACKET, 1, handle, count)
            else:
                cpu.emit("lmp_emit_event", 19, PACKET, 1, handle, count)
        deliver(EVENT)
        le = (outstanding - count) & 255 if handle == 80 and outstanding else outstanding
        classic = outstanding - 1 if handle == 48 and outstanding else outstanding
        require(pair.factory.read(controller("le_outstanding"), "B") == (le,) and
                pair.factory.read(controller("outstanding"), "B") == (classic,) and
                pair.factory.read(controller("acl_completed"), "I") == (7 + (handle == 48),),
                "Completion credits from the controller encoders")
    # Connection Update Complete forwards the full handle word.
    for handle in (0, 0x50, 0x100, 0xfff, 0x1000, 0xffff):
        packet = pack("<BBHHHH", 3, 0, handle, 6, 0, 100)
        require(event(62, packet) == [("hold", handle)], "LE update handle width")
    for command, connect in product((1, 3, 5, 7), (0, 1, 3)):
        configure(connect=connect)
        effects = event(62, bytes([command, 0, 80, 0, 1, 1])+rng.randbytes(16))
        if command == 5 and connect == 1:
            key = pair.factory.load(controller("local_key"), 16)
            address = pair.factory.load(controller("le_address"), 6)
            values = (key, bytes(2)+key[:8], key, bytes(1)+address)
            expected = [pack("<4HB", 80, len(value)+5, len(value)+1, 6, code)+value
                        for code, value in enumerate(values, 6)]
            require([e[1] for e in effects if e[0] == "acl"] == expected,
                    "LE distribution packet order, lengths and values")
    configure(connect=1)
    for cpu in pair.both:
        cpu.advance_handle = True
    effects = event(62, bytes([5, 0, 80, 0, 1, 1])+bytes(16))
    require([e[1][:2] for e in effects if e[0] == "acl"] ==
            [pack("<H", 80 + 0x101*i) for i in range(4)], "Reload both handle bytes per reply")
    for cpu in pair.both:
        cpu.advance_handle = False

    # Core ah example. Test both ends of the ten-entry peer history.
    irk = bytes.fromhex("ec0234a357c8ad05341010a60a397d9b")[::-1]
    address = bytes.fromhex("aa fb 0d 94 81 70")
    connected = bytes.fromhex("01 00 50 f0 01 01")
    for index in (0, 9):
        configure(connect=3)
        local = rng.randbytes(16)
        for cpu in pair.both:
            cpu.store(controller(f"le_peers[{index}].peer_key"), irk + local)
            cpu.peer_comparisons = 0
        event(62, connected + address + bytes(7))
        for cpu in pair.both:
            require(cpu.peer_comparisons == index+1, "One comparison per selected peer slot")
            cpu.peer_comparisons = None
        require(pair.factory.load(controller("flashplay.local_key"), 48) == local + local + irk,
                "Resolved LE peer")
        require(pair.factory.read(controller("le_handle"), "H") == (80,), "Masked LE handle")

    # A changed address is visible on the next history entry. Changes to
    # either half must not affect the snapshot for the current entry.
    local = rng.randbytes(16)
    for index, offset in product((0, 1, 9), range(6)):
        configure(connect=3)
        other = bytearray(address)
        other[offset] ^= 1
        original, following = (other, address) if index else (address, other)
        for cpu in pair.both:
            cpu.store(controller(f"le_peers[{index}].peer_key"), irk + local)
            cpu.next_address = following[::-1]
        event(62, connected + original + bytes(7))
        for cpu in pair.both:
            require(cpu.next_address is None, "Address replaced during the first comparison")
            require(cpu.load(controller("flashplay.local_key"), 48) == local + local + irk,
                    "Peer lookup samples the whole address at each slot")

    configure()
    peer = bytes(range(6))
    for cpu in pair.both:
        cpu.store(controller("peer_address"), peer)
    reply = PIN_REPLY + peer[::-1] + b"\x04" + b"0000" + bytes(len(PIN_TAIL))
    require(event(22, peer[::-1]) == [("hci", 1, reply)], "PIN length and full HCI field")
    # Observe the ordering seen by the wired-mode and reconnect workers.
    for reason, flags in product((8, 19, 20, 21, 22, 34), (0, 128, 1 << 19, 1 << 20, 1 << 29)):
        configure(flags=flags)
        for cpu in pair.both:
            for flag, value in zip(DISCONNECT, (1, 1, 0), strict=True):
                cpu.write(flag, "B", value)
            cpu.watch_disconnect = []
        event(5, pack("<BHB", 0, 48, reason))
        a, b = pair.both
        require(a.watch_disconnect is b.watch_disconnect is None, "Reached advertising restart")
        require(a.disconnect_trace == b.disconnect_trace,
                f"Disconnect {reason} flags {flags:#x}: "
                f"{a.disconnect_trace} != {b.disconnect_trace}")
    # Change the retry flag at the instant USB is requested. Even if
    # the original flags were sampled for the remote-user case, the final
    # decision uses the flag after this publication.
    for reason, retry in product((8, 19, 21, 22, 34), (0, 1)):
        configure(flags=retry << 29)
        for cpu in pair.both:
            for flag, value in zip(DISCONNECT, (1, 1, 0), strict=True):
                cpu.write(flag, "B", value)
            cpu.watch_disconnect = []
            cpu.toggle_retry = True
        event(5, pack("<BHB", 0, 48, reason))
        a, b = pair.both
        require(a.disconnect_trace == b.disconnect_trace, "USB and retry handoff")
        for cpu in pair.both:
            require(not cpu.toggle_retry and cpu.watch_disconnect is None, "Observed USB request")
            require(cpu.disconnect_trace[-1] == (0, int(reason != 34), retry),
                    "Late retry state and LMP timeout cleanup")
    # A retry and a profile publication each have an observable
    # intermediate state before the second byte becomes visible.
    for address, first, second, code, data in (
            (controller("retry_action"), 2, 10, 3, bytes([4, 48, 0])+bytes(8)),
            (controller("flashplay"), 0x55, 0xaa, 62,
             bytes([5, 0, 80, 0, 1, 1])+bytes(16))):
        configure(flags=1 << 19, connect=1)
        for cpu in pair.both:
            cpu.observe_publication(address)
        event(code, data)
        for cpu in pair.both:
            require(cpu.publication == [(0, 0), (first, 0), (first, second)],
                    f"Host field {address} publication {cpu.publication}")

    # A host change during an allocation must affect subsequent stores.
    for cpu in pair.both:
        cpu.store(CONTROLLER, bytes(5924))
        cpu.store(HOST, bytes(4*HOST_SIZE))
        cpu.write(POOL_OWNER, "I", SECOND_POOL)
        cpu.handoff = True
    require(deliver(START) == [("allocate", HOST_SIZE), ("allocate", 2048), reset],
            "Host handoff reset")
    for cpu in pair.both:
        require(not cpu.handoff and cpu.load(HOST, HOST_SIZE) == bytes(HOST_SIZE),
                "Superseded host stays empty")
        require(cpu.read(ACTIVE_HOST + field("HciHost.events"), "IBB") == (SECOND_POOL, 1, 1),
                "Active host owns the event queue and first command")

    # Each allocation is published before its null check. Each failure
    # starts with interrupts enabled and ends with the CPU halted.
    allocations = [("allocate", HOST_SIZE), ("allocate", 2048), ("pool", POOL, 512)]
    for step, failed in enumerate((HOST_SIZE, 2048, None), 1):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(5924))
            cpu.write(controller("host"), "I", ACTIVE_HOST)
            cpu.store(HOST, b"\xa5"*HOST_SIZE)
            cpu.store(POOL, b"\xa5"*2048)
            cpu.write(LOCK_DEPTH, "I", 0)
            cpu.cpu.set_reg("icfg", 0x300)
            cpu.launch()
            cpu.fail_size = failed
            cpu.hook("lbuf_init", cpu.reject_pool)
            assertion = cpu.symbols["cpu_assert_debug"]
            cpu.cpu.add_breakpoint(assertion)
            cpu.stops += (assertion,)
        require(deliver(START) == allocations[:step], "No HCI reset after a failed allocation")
        for cpu in pair.both:
            require(cpu.cpu.pc == cpu.stops[-1], "Host startup assertion")
            check_assert_halt(cpu)
            require(cpu.read(controller("host_ready"), "B") == (0,),
                    "Incomplete host stays inactive")
            require(cpu.read(controller("host"), "I") == (0 if step == 1 else HOST,),
                    "Host allocation published")
            expected = (b"\xa5"*HOST_SIZE if step == 1 else
                        pack("<III", POOL if step == 3 else 0, 0, 0))
            require(cpu.load(HOST, HOST_SIZE) == expected, "Incomplete host allocation")
            require(cpu.load(POOL, 2048) == (bytes(2048) if step == 3 else b"\xa5"*2048),
                    "Only a successful allocation clears the arena")
    return pair.results()


def test_full_inbox(elf, app):
    """H4 posts once even when the host cannot accept another message."""
    pair = boot(elf, app)
    packet = bytes(range(256))
    pair.windows += ((HOST, HOST_SIZE), (POOL, 512), (PACKET, len(packet)))
    name = pair.address("stack_name")
    pair.call("task_create", 0x1DF0000, 0, name)
    pair.call("lbuf_init", POOL, 512, 4, 0, result=True)
    for cpu in pair.both:
        cpu.write(controller("host"), "I", HOST)
        cpu.write(HOST, "III", POOL, POOL, 2)
        cpu.store(PACKET, packet)
    # Sixteen records of twelve words including the header fill all 768 bytes.
    for _ in range(16):
        require(pair.call("os_taskq_post_type", name, EVENT, 11, PACKET, result=True) == 0,
                "Fill host mailbox")
    require(pair.call("os_taskq_post_type", name, EVENT, 0, 0, result=True) == 21, "Full host mailbox")

    def post(cpu, target, kind, count, data):
        require(cpu.load(target, 8) == b"btstack\0", "H4 destination")
        words = cpu.read(data, f"{count}I") if count else ()
        cpu.events.append((kind, *words))

    for cpu in pair.both:
        cpu.observe_call("os_taskq_post_type", lambda *args, c=cpu: post(c, *args))
    # The transport narrows the type and length before handing off to the host.
    for kind, length, message in ((0x102, 0x10005, (ACL, PACKET, 5)),
                                  (0x104, 0x10100, (EVENT,))):
        require(pair.call("h4_write", kind, PACKET, length, result=True) == 0,
                "H4 ignores a failed post")
        require(pair.factory.events == pair.rebuilt.events == [message], "Single H4 post")

    # The failed wake leaves the copied event in the FIFO. Its one-byte length
    # wraps to zero, but the copy uses all sixteen bits of the length.
    for cpu in pair.both:
        cpu.store(PACKET, bytes(len(packet)))
    event = pair.call("lbuf_pop", POOL, 1, result=True)
    require(event and pair.factory.load(event, 1+len(packet)) == b"\0"+packet, "Retained event")
    pair.call("lbuf_free", event)
    require(not pair.call("lbuf_pop", POOL, 1, result=True), "Only events enter the FIFO")
    return pair.results()


def test_inbox(elf, app):
    """Drive H4, the task queue and the host together, including packet ownership."""
    class InboxMachine(Stacks):
        windows = ((CONTROLLER, 5924), (HOST, HOST_SIZE), (POOL, 2048), (PACKET, 128))

    pair = boot(elf, app, InboxMachine)
    pair.windows += InboxMachine.windows
    name = at("stack_name")
    expected = bytearray(b"\xa5"*32)
    pair.call("task_create", 0x1DF0000, 0, name)
    pair.call("lbuf_init", POOL, 512, 4, 0, result=True)
    for cpu in pair.both:
        cpu.write(controller("host"), "I", HOST)
        cpu.write(controller("connection_handle"), "B", 48)
        cpu.write(controller("mode"), "B", 18)
        cpu.write(HOST, "III", POOL, POOL, 2)
        cpu.write(at("hci_transport"), "I", cpu.symbols["h4_controller"])

    # Events are copied to the pool. Changing the source must not affect
    # the mode change already queued for the host.
    for cpu in pair.both:
        cpu.write(PACKET, "8B", 0x14, 6, 0, 48, 0, 2, 16, 0)
    pair.call("transport_send", 4, PACKET, 8)
    for cpu in pair.both:
        cpu.store(PACKET, bytes(8))

    # ACL traffic transfers ownership of the original receive buffer.
    # Change the channel between posting and dispatch. Only the low half
    # of the H4 length argument reaches the queue.
    mail = [(EVENT,)]
    for handle, offset in ((48, 32), (80, 64)):
        data = PACKET + offset
        for cpu in pair.both:
            cpu.write(data, "4H", handle | 0x2000, 20, 16, 0x100)
            cpu.store(data+8, b"\xff"*16)
        pair.call("transport_send", 2, data, 0x10000+24)
        for cpu in pair.both:
            cpu.write(data+6, "H", 0x100 + handle)
        mail.append((ACL, data, 24))

    signal = PACKET+112
    for cpu in pair.both:
        cpu.write(PACKET+96, "I", signal)
    require(not pair.call("os_taskq_post_type", name, STOP, 1, PACKET+96, result=True),
            "Queue host stop")
    mail.append((STOP, signal))

    for cpu in pair.both:
        cpu.notices = []
        for symbol in ("classic_release_acl", "le_release_acl", "semaphore_post", "os_time_dly"):
            cpu.hook(symbol,
                     lambda value, *_, m=cpu, tag=symbol: m.notices.append((tag, value)))
        cpu.stops = start_host(cpu)
        cpu.inbox = cpu.cpu.r[0]
        cpu.store(cpu.inbox, expected)

    for item in mail:
        pack_into("<" + "I"*len(item), expected, 0, *item)
        for cpu in pair.both:
            cpu.resume(cpu.cpu.pc, 50000, cpu.stops)
            require(cpu.cpu.pc in cpu.stops and cpu.cpu.r[0] == cpu.inbox, "Host mailbox wait")
            require(cpu.load(cpu.inbox, 32) == expected, "Posted words and untouched inbox tail")
        pair.check("host_task")
    require(pair.factory.read(controller("report_interval"), "B") == (2,), "Copied sniff interval")
    require(pair.factory.read(controller("classic_channel"), "H") == (0x130,),
            "Classic ACL channel")
    require(pair.factory.read(controller("att_channel"), "H") == (0x150,), "LE ACL channel")
    for cpu in pair.both:
        require(cpu.notices == [("classic_release_acl", PACKET+32), ("le_release_acl", PACKET+64),
                                ("semaphore_post", signal), ("os_time_dly", 10000)],
                "ACL releases and host stop")
    return pair.results()


def test_acl(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 6712), (PACKET, 256),
                                 (at("runtime", "le_signal_id"), 1)), AclHost)
    for cpu in pair.both:
        cpu.launch(acl_only=True)
        cpu.write(controller("connection_handle"), "B", 48)
        cpu.write(controller("flashplay.pair"), "B", 1)
    for handle, channel, pdu in (
            (48, 1, pack("<BBHH", 10, 1, 2, 2)),
            (80, 5, pack("<BB5H", 18, 25, 8, 9, 9, 99, 600)),
            (80, 4, pack("<BH", 10, 14)),
            (80, 4, pack("<BHH", 18, 41, 1)),
            (80, 4, b"\x52\x27\x00\x11\x24\x33"),
            (80, 4, pack("<BHHH", 8, 22, 40, 0x2803)),
            (80, 4, pack("<BHH", 18, 50, 0)),
            (80, 4, pack("<BH", 10, 14))):
        packet = pack("<4H", handle | 0x2000, len(pdu)+4, len(pdu), channel) + pdu
        for cpu in pair.both:
            cpu.store(PACKET, packet)
            cpu.deliver(ACL, argument=PACKET, length=len(packet))
        pair.check("host_task")
        events = pair.factory.events
        require(events == pair.rebuilt.events, "Host ACL effects")
        require(events[-1] == ("classic release" if handle == 48 else "le release", PACKET),
                "Return to the correct packet pool")
        if channel == 5:
            require(events[0][0] == "acl" and events[0][1][8:10] == bytes([19, 25]), "Signaling")
    for cpu in pair.both:
        require(cpu.load(at("board", "left"), 2) == b"\x24\x33", "Host task to motor feedback")
    # A missing or short record reuses the previous bytes of the buffer. The
    # first history below is complete and shows where the buffer is.
    address = b"ABCDEF"
    identity = bytes(range(16))
    rng = Random(104)
    for prefix in (b"\x55\x03" + rng.randbytes(HISTORY_SIZE-2), b"", b"\x55",
                   b"\x55\x03" + rng.randbytes(PEER-1)):
        prior = b"\x55\x07" + rng.randbytes(HISTORY_SIZE-2)
        for pdu in (b"\x08" + identity, b"\x09\x01" + address):
            packet = pack("<4H", 0x2050, len(pdu)+4, len(pdu), SECURITY) + pdu
            for cpu in pair.both:
                cpu.store(PACKET, packet)
                cpu.history_prefix = prefix
                if pdu[0] == 9 and cpu.history is not None:
                    cpu.store(cpu.history, prior)
                cpu.deliver(ACL, argument=PACKET, length=len(packet))
            pair.check("host_task")
        expected = bytearray(prefix + prior[len(prefix):])
        expected[1] += 1
        start = 2 + PEER*expected[1]
        key = pair.factory.load(controller("local_key"), 16)
        expected[start:start+PEER] = address + identity + key
        for cpu in pair.both:
            require(cpu.events == [("read", HISTORY, HISTORY_SIZE),
                                   ("write", HISTORY, expected),
                                   ("le release", PACKET)], "Host task update after short read")

    # Read the handle through an observable window. Return a different
    # packet for the first byte read by the dispatcher. Only pool ownership
    # follows the handle from before the handoff.
    window = 0x30000
    for owner, routed in ((48, 48), (79, 80), (80, 48), (0x130, 48), (0x130, 80)):
        for cpu in pair.both:
            cpu.write(controller("classic_channel"), "H", 0)
            cpu.write(controller("att_channel"), "H", 0)
            data = bytearray(pack("<4H", owner | 0x2000, 20, 16, 0x1ff) + bytes(16))
            reads = []

            def read_acl(address, width, write, value):
                offset = address - window
                if not 0 <= offset < len(data):
                    return cpu.mmio(address, width, write, value)
                require(not write and offset+width <= len(data), "Read ACL window")
                if len(reads) == 2:
                    pack_into("<H", data, 0, routed | 0x2000)
                reads.append((offset, width))
                return int.from_bytes(data[offset:offset+width], "little")

            cpu.cpu.set_mmio(read_acl)
            try:
                cpu.deliver(ACL, argument=window, length=len(data))
            finally:
                cpu.cpu.set_mmio(cpu.mmio)
            require(reads[:3] == [(0, 1), (1, 1), (0, 1)], "Pool and route handle read order")
            require(cpu.events[-1] == ("classic release" if owner < 80 else "le release", window),
                    "ACL packet returned to its original pool")
            channel = controller("classic_channel" if routed == 48 else "att_channel")
            require(cpu.read(channel, "H") == (0x1ff,), "Dispatch the new handle")
        pair.check("host_task")
    return pair.results()


class HeaderObserver(Host):
    # The Controller up to the last field that a header sets.
    window = field("Controller.classic_channel") + 2

    # Observe the bytes that other tasks read, including the unmasked handle.
    def run(self, count):
        steps = super().run(1)
        snapshot = self.load(CONTROLLER, self.window)
        for offset in self.offsets:
            if snapshot[offset] != self.previous[offset]:
                self.changes.append((offset, snapshot[offset]))
                if self.replace == offset:
                    self.store(self.destination, self.replacement)
                    self.replace = None
        self.previous = snapshot
        return steps


def test_headers(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, HeaderObserver.window), (PACKET, 16)), HeaderObserver)
    channel = field("Controller.classic_channel")
    argument = field("Controller.channel_argument")
    att = field("Controller.att_channel")
    le_handle = field("Controller.le_handle")
    request = field("Controller.le_request")
    end = field("Controller.le_request.end")
    for handle in (0xa030, 0xb051):
        classic = handle & 255 == 48
        # An unrecognized CID and opcode keep the observation to the header.
        data = pack("<4H", handle, 12, 8, 0x1234) + bytes.fromhex("ff 42 56 78 9a bc de f0")
        classic_fields = (channel, channel+1, field("Controller.request_id"), argument, argument+1)
        le_fields = (att, att+1, le_handle, le_handle+1, *range(request, request+6))
        cases = [(None, 0, b"")]
        if classic:
            cases.extend([(channel, PACKET+7, b"Z"), (argument, PACKET+13, b"Q")])
        else:
            cases.extend([(att, PACKET+7, b"Z"), (att, PACKET, b"P"),
                          (le_handle, controller("att_channel"), b"xy"),
                          (request, PACKET+9, b"abcd"), (end, PACKET+12, b"T")])
        for trigger, destination, replacement in cases:
            for cpu in pair.both:
                cpu.store(CONTROLLER, bytes(HeaderObserver.window))
                cpu.write(controller("connection_handle"), "B", 48)
                cpu.store(PACKET, data)
                cpu.previous = cpu.load(CONTROLLER, HeaderObserver.window)
                cpu.offsets = classic_fields if classic else le_fields
                cpu.changes = []
                cpu.replace, cpu.destination, cpu.replacement = trigger, destination, replacement
            pair.call("host_acl", PACKET, len(data))
            a, b = pair.both
            require(a.replace is None and b.replace is None, "ACL header observation reached")
            expected = a.changes
            if not classic:
                # The factory code stores the handle with the flags above it
                # and then masks them. Here only the handle is stored.
                require((le_handle+1, handle >> 8) in expected, "Unmasked LE handle")
                expected = [change for change in expected
                            if change not in ((le_handle+1, handle >> 8), (le_handle+1, 0))]
            require(expected == b.changes,
                    f"Header writes at {trigger}: {a.changes} != {b.changes}")
            if trigger is None:
                if classic:
                    expected = list(zip(classic_fields, b"\x34\x12\x42\x9a\xbc"))
                else:
                    expected = list(zip(le_fields[:4], b"\x34\x12\x51\xb0"))
                    expected.append((le_handle+1, 0))
                    expected.extend(zip(le_fields[4:], b"\x34\x12\x42\x56\x78\x9a"))
                require(a.changes == expected, f"Factory ACL header stores: {a.changes}")
    return pair.results()
