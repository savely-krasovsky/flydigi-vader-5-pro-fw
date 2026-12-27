"""Feed H4 events to the real host task on each PI32v2 CPU."""

from itertools import product
from random import Random
from struct import pack, pack_into

from board import CONTROLLER
from diff_host_init import Host, HOST, INFO
from diff_kernel import KernelPair
from diff_le_acl import ACL_FRAME, HISTORY, HISTORY_SIZE, PEER, SECURITY
from machine import RETURN, require

EVENT, ACL, START, STOP = 0x400001, 0x400002, 0x400004, 0x400005
POOL, PACKET = 0x18400, 0x18C00
ARENA_OWNER, POOL_OWNER, ACTIVE_HOST = HOST+12, HOST+24, HOST+36
SECOND_POOL = 0x1A000
HOST_STACK_TOP = 0x21000
HOST_INBOX = HOST_STACK_TOP - 336
HOST_FRAME = 380


def start_host(machine):
    wait = machine.symbols.get("task_wait", 0x2646)
    stops = (wait, wait+0x2000000)
    for pc in stops:
        machine.cpu.add_breakpoint(pc)
    machine.cpu.set_reg("sp", HOST_STACK_TOP)
    machine.cpu.set_reg("rets", RETURN)
    machine.cpu.pc = machine.symbols.get("host_task", 0x1E1311C)
    machine.terminated = False
    machine.resume(machine.cpu.pc, 2000, stops)
    return stops


class HostTask(Host):
    watch_disconnect = None
    toggle_retry = False
    observe_pair = None

    def observe_publication(self, offset):
        self.write(CONTROLLER+offset, "BB", 0, 0)
        self.observe_pair = CONTROLLER+offset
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
            if self.cpu.pc == self.symbols.get("host_resume_advertising", 0x1E0FBA0):
                self.disconnect_trace = self.watch_disconnect
                self.watch_disconnect = None
            else:
                state = tuple(self.load(CONTROLLER+field, 1)[0] for field in (61, 440, 496))
                if not self.watch_disconnect or self.watch_disconnect[-1] != state:
                    self.watch_disconnect.append(state)
                    if self.toggle_retry and state[2] == 1:
                        flags, = self.read(CONTROLLER+328, "I")
                        self.write(CONTROLLER+328, "I", flags ^ (1 << 29))
                        self.toggle_retry = False
        if self.handoff and self.cpu.pc == self.symbols.get("buffer_init", 0x1E2AFD6):
            require(self.cpu.r[:2] == [SECOND_POOL, 512], "Live arena after clearing the first pool")
            self.write(CONTROLLER+508, "I", ACTIVE_HOST)
            self.handoff = False
        return steps

    def fill(self, dst, value, size, unused):
        result = super().fill(dst, value, size, unused)
        # Address resolution zeroes the input block after sampling a peer.
        if self.next_address is not None and size == 16 and not value:
            self.store(CONTROLLER+626, self.next_address)
            self.next_address = None
        if self.handoff and dst == POOL:
            require((value, size) == (0, 2048), "Clear the allocated host arena")
            require(self.read(ARENA_OWNER, "I") == (POOL,), "Arena published to the new host")
            self.write(CONTROLLER+508, "I", POOL_OWNER)
        return result

    def launch(self, acl_only=False):
        self.write(0xE570, "I", self.symbols.get("h4_controller", 0x1E17BE8))
        self.hook(self.symbols.get("malloc", 0x1E2E53E), self.allocate)
        self.hook(self.symbols.get("controller_route_acl", 0x1E184DC), self.acl)
        if acl_only:
            self.hook(self.symbols.get("classic_release_acl", 0x1E20B66),
                      lambda pointer, *_: self.event("classic release", pointer))
            self.hook(self.symbols.get("le_release_acl", 0x1E1A880),
                      lambda pointer, *_: self.event("le release", pointer))
        else:
            self.hook(self.symbols.get("le_hold_connection", 0x1E1C90E),
                      lambda handle, *_: self.event("hold", handle))
            self.hook(self.symbols.get("semaphore_post", 0x1EF2),
                      lambda pointer, *_: self.event("signal", pointer))
        self.stops = start_host(self)

    def allocate(self, size, *_):
        if self.handoff and size == 2048:
            require(self.load(HOST, 12) == bytes(12), "New host cleared before allocating its arena")
            self.write(CONTROLLER+508, "I", ARENA_OWNER)
        self.event("allocate", size)
        return {12: HOST, 2048: POOL}[size]

    def acl(self, data, size, *_):
        self.event("acl", self.load(data, size))
        if self.advance_handle:
            if self.reply_address is None:
                self.reply_address = data
            require(data == self.reply_address, "One workspace for the four SMP packets")
            handle, = self.read(CONTROLLER+194, "H")
            self.write(CONTROLLER+194, "H", handle + 0x101)

    def emit(self, sender, address, *args):
        # Give the controller its own stack and preserve the waiting task.
        cpu = self.cpu
        regs = list(cpu.r)
        pc, stack, ret = cpu.pc, cpu.get_reg("sp"), cpu.get_reg("rets")
        self.call(self.symbols.get(sender, address), *args)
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

    def record_read(self, key, dst, size, unused):
        require((key, size) == (HISTORY, HISTORY_SIZE), "Nested ACL history read")
        self.event("read", key, dst, size)
        if self.history_prefix:
            self.store(dst, self.history_prefix)
        return len(self.history_prefix)

    def record_write(self, key, src, size, unused):
        require((key, size) == (HISTORY, HISTORY_SIZE), "Nested ACL history write")
        self.event("write", key, src, self.load(src, size))
        return size


class EventHost(HostTask):
    # Observe the H4 pool and its owner together with the controller and
    # tick counter. Only Classic completions sample jiffies before crediting.
    # The top 336 bytes contain the inbox, address resolution workspace
    # and short H4 reply. The total frame size also fixes the location
    # of the nested ACL record buffer when a read is incomplete.
    ordered_windows = ((CONTROLLER, 5924), (0x2968, 8), (HOST, 48), (POOL, 2048),
                       (HOST_INBOX, HOST_STACK_TOP - HOST_INBOX))

    fail_size = None
    peer_comparisons = None
    handoffs = None

    def event(self, *fields):
        super().event(*fields)
        if self.handoffs:
            for offset, value in self.handoffs.pop(fields, ()):
                self.write(CONTROLLER+offset, "B", value)

    def compare(self, left, right, size, unused):
        if self.peer_comparisons is not None and size == 3:
            # These are distinct three-octet snapshots in the host frame.
            require((left, right) == (HOST_STACK_TOP-279, HOST_STACK_TOP-282),
                    "Peer lookup comparison buffers")
            self.peer_comparisons += 1
        return super().compare(left, right, size, unused)

    def allocate(self, size, *_):
        pointer = super().allocate(size)
        return 0 if self.fail_size == size else pointer

    def reject_pool(self, memory, size, *_):
        self.event("pool", memory, size)
        return 0

    def launch(self):
        super().launch()
        require(self.cpu.r[0] == HOST_INBOX, "H4 task inbox")
        require(self.cpu.get_reg("sp") == HOST_STACK_TOP - HOST_FRAME, "H4 task frame")

    def acl(self, data, size, *_):
        # Skip the H4 type byte in the 50-byte SMP workspace.
        require(data == HOST_STACK_TOP - 50 + 1, "SMP reply address")
        super().acl(data, size)


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (0x2968, 8), (0x29bc, 1), (HOST, 48),
                                 (INFO, 172), (POOL, 2048), (SECOND_POOL, 512)), EventHost)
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
            cpu.emit("transport_send", 0x1E17EA4, 4, PACKET, len(packet))
        return deliver(EVENT)

    require(not deliver(START, 22) and not deliver(0x400003), "Ignore empty and unused messages")
    reset = ("hci", 1, b"\x03\x0c\0")
    require(deliver(START) == [("allocate", 12), ("allocate", 2048), reset], "Host pool and reset")
    require(deliver(START) == [reset], "Restart without allocating")
    for _ in range(15):
        event(14, bytes([1, 3, 12, 0]))
    require(pair.factory.read(HOST+8, "BB") == (2, 36), "Sequence completed")
    require(deliver(STOP, argument=PACKET) == [("signal", PACKET), ("delay", 10000)], "Suspend")

    def configure(mode=18, request=17, handle=48, flags=0, connect=0):
        state = bytearray(rng.randbytes(5924))
        state[64], state[88], state[92], state[97], state[1327] = 21, handle, mode, request, connect
        pack_into("<H", state, 194, 80)
        pack_into("<I", state, 328, flags)
        pack_into("<I", state, 508, HOST)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)

    for mode, request, active, marker, status in product(
            (15, 18, 19, 20), (1, 17), (0, 1), (0, 1, 2), (0, 4)):
        configure(mode, request, flags=active << 19)
        data = bytearray(rng.randbytes(11))
        data[:3] = bytes([status, 48, 0])
        if marker == 1:
            for cpu in pair.both:
                cpu.store(CONTROLLER+772, b"\1\1")
        elif marker == 2:
            data[7:9] = b"\xaa\x55"
        sdp = pair.factory.load(CONTROLLER+178, 4)
        event(3, data)
        if request == 17 and not status and marker:
            require(pair.factory.read(CONTROLLER+176, "H") == (0x40,) and
                    pair.factory.load(CONTROLLER+178, 4) == sdp, "Direct HID control CID")
        event(6, data[:3])
        event(8, data[:4])
        if request == 17:
            require(pair.factory.read(CONTROLLER+176, "H") == (0x40,) and
                    pair.factory.load(CONTROLLER+178, 4) == sdp, "HID control after encryption")
    # Connection Complete chooses the incoming or outgoing sequence once.
    # Each subsequent HCI command uses the live handle. The outgoing path
    # checks the mode after six ticks and the pending flag after two more.
    complete = pack("<BH6sBB", 0, 48, b"ABCDEF", 1, 0)
    packet_type = ("hci", 1, pack("<HBHH", 0x040f, 4, 48, 0x3318))
    configure(mode=19, request=1)
    for cpu in pair.both:
        cpu.handoffs = {packet_type: ((88, 50), (92, 18))}
    policy = ("hci", 1, pack("<HBHH", 0x080d, 4, 50, 5))
    require(event(3, complete) == [packet_type, policy], "Incoming policy after HCI delivery")

    for pending in (0, 1):
        configure(mode=18, request=17)
        for cpu in pair.both:
            cpu.write(CONTROLLER+340, "B", 1-pending)
            cpu.handoffs = {
                ("delay", 1): ((97, 1),),
                ("delay", 6): ((88, 51), (92, 19)),
                ("delay", 2): ((88, 52), (340, pending)),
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
            cpu.write(CONTROLLER+47, "B", 7)
            cpu.write(CONTROLLER+49, "B", 9)
            cpu.write(CONTROLLER+332, "I", flags)
            cpu.write(CONTROLLER+344, "B", 0)
        # The Classic encoder always reports success. Feed the other
        # status directly through H4 to cover the host's failure path.
        if status:
            event(20, pack("<BHBH", status, 48, policy, interval))
        else:
            for cpu in pair.both:
                cpu.emit("mode_change", 0x1E1CB2E, policy, 48, interval)
            deliver(EVENT)
        if not status and policy == 2:
            flags |= sniff
        elif not status and policy == 0:
            flags &= ~sniff
        expected = ticks if not status and mode == 18 and policy == 2 else 7
        require(pair.factory.read(CONTROLLER+47, "B") == (expected,), "Switch sniff interval")
        require(pair.factory.read(CONTROLLER+332, "I") == (flags,), "Host sniff flag")
        require(pair.factory.read(CONTROLLER+344, "B") == (1,) and
                pair.factory.read(CONTROLLER+49, "B") == (0,), "Report after mode change")
    # Both workers encode Number Of Completed Packets as 1H2. Classic
    # credits one packet per event. LE subtracts the low count octet.
    for handle, count, outstanding in product((48, 49, 80), (0, 1, 23, 256, 257), (0, 2)):
        configure()
        for cpu in pair.both:
            cpu.write(CONTROLLER+5, "B", outstanding)
            cpu.write(CONTROLLER+106, "B", outstanding)
            cpu.write(CONTROLLER+448, "I", 7)
            cpu.store(PACKET, b"1H2\0")
            if handle == 80:
                cpu.emit("hci_event", 0x1E17EB8, 19, PACKET, 1, handle, count)
            else:
                cpu.emit("lmp_emit_event", 0x1E1CAFC, 19, PACKET, 1, handle, count)
        deliver(EVENT)
        le = (outstanding - count) & 255 if handle == 80 and outstanding else outstanding
        classic = outstanding - 1 if handle == 48 and outstanding else outstanding
        require(pair.factory.read(CONTROLLER+5, "B") == (le,) and
                pair.factory.read(CONTROLLER+106, "B") == (classic,) and
                pair.factory.read(CONTROLLER+448, "I") == (7 + (handle == 48),),
                "Completion credits from the controller encoders")
    # Connection Update Complete forwards the full handle word.
    for handle in (0, 0x50, 0x100, 0xfff, 0x1000, 0xffff):
        packet = pack("<BBHHHH", 3, 0, handle, 6, 0, 100)
        require(event(62, packet) == [("hold", handle)], "LE update handle width")
    for command, connect in product((1, 3, 5, 7), (0, 1, 3)):
        configure(connect=connect)
        effects = event(62, bytes([command, 0, 80, 0, 1, 1])+rng.randbytes(16))
        if command == 5 and connect == 1:
            key = pair.factory.load(CONTROLLER+5890, 16)
            address = pair.factory.load(CONTROLLER+632, 6)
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
            cpu.store(CONTROLLER+5374+index*38, irk + local)
            cpu.peer_comparisons = 0
        event(62, connected + address + bytes(7))
        for cpu in pair.both:
            require(cpu.peer_comparisons == index+1, "One comparison per selected peer slot")
            cpu.peer_comparisons = None
        require(pair.factory.load(CONTROLLER+1328, 48) == local + local + irk, "Resolved LE peer")
        require(pair.factory.read(CONTROLLER+194, "H") == (80,), "Masked LE handle")

    # A changed address is visible on the next history entry. Changes to
    # either half must not affect the snapshot for the current entry.
    local = rng.randbytes(16)
    for index, offset in product((0, 1, 9), range(6)):
        configure(connect=3)
        other = bytearray(address)
        other[offset] ^= 1
        original, following = (other, address) if index else (address, other)
        for cpu in pair.both:
            cpu.store(CONTROLLER+5374+index*38, irk + local)
            cpu.next_address = following[::-1]
        event(62, connected + original + bytes(7))
        for cpu in pair.both:
            require(cpu.next_address is None, "Address replaced during the first comparison")
            require(cpu.load(CONTROLLER+1328, 48) == local + local + irk,
                    "Peer lookup samples the whole address at each slot")

    configure()
    peer = bytes(range(6))
    for cpu in pair.both:
        cpu.store(CONTROLLER+626, peer)
    reply = b"\x0d\x04\x17" + peer[::-1] + b"\x04" + b"0000uart\0plnk\0\x00\x01"
    require(event(22, peer[::-1]) == [("hci", 1, reply)], "PIN length and full HCI field")
    # Observe the ordering seen by the wired-mode and reconnect workers.
    for reason, flags in product((8, 19, 20, 21, 22, 34), (0, 128, 1 << 19, 1 << 20, 1 << 29)):
        configure(flags=flags)
        for cpu in pair.both:
            for offset, value in ((61, 1), (440, 1), (496, 0)):
                cpu.write(CONTROLLER+offset, "B", value)
            cpu.watch_disconnect = []
        event(5, pack("<BHB", 0, 48, reason))
        a, b = pair.both
        require(a.watch_disconnect is b.watch_disconnect is None, "Reached advertising restart")
        require(a.disconnect_trace == b.disconnect_trace,
                f"Disconnect {reason} flags {flags:#x}: {a.disconnect_trace} != {b.disconnect_trace}")
    # Change the retry flag at the instant USB is requested. Even if
    # the original flags were sampled for the remote-user case, the final
    # decision uses the flag after this publication.
    for reason, retry in product((8, 19, 21, 22, 34), (0, 1)):
        configure(flags=retry << 29)
        for cpu in pair.both:
            for offset, value in ((61, 1), (440, 1), (496, 0)):
                cpu.write(CONTROLLER+offset, "B", value)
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
    for offset, first, second, code, data in (
            (104, 2, 10, 3, bytes([4, 48, 0])+bytes(8)),
            (1324, 0x55, 0xaa, 62, bytes([5, 0, 80, 0, 1, 1])+bytes(16))):
        configure(flags=1 << 19, connect=1)
        for cpu in pair.both:
            cpu.observe_publication(offset)
        event(code, data)
        for cpu in pair.both:
            require(cpu.publication == [(0, 0), (first, 0), (first, second)],
                    f"Host field {offset} publication {cpu.publication}")

    # A host change during an allocation must affect subsequent stores.
    for cpu in pair.both:
        cpu.store(CONTROLLER, bytes(5924))
        cpu.store(HOST, bytes(48))
        cpu.write(POOL_OWNER, "I", SECOND_POOL)
        cpu.handoff = True
    require(deliver(START) == [("allocate", 12), ("allocate", 2048), reset], "Host handoff reset")
    for cpu in pair.both:
        require(not cpu.handoff and cpu.load(HOST, 12) == bytes(12), "Superseded host stays empty")
        require(cpu.read(ACTIVE_HOST+4, "IBB") == (SECOND_POOL, 1, 1),
                "Active host owns the event queue and first command")

    # Each allocation is published before its null check. The assertion
    # may return, in which case startup must stay in the fatal loop.
    allocations = [("allocate", 12), ("allocate", 2048), ("pool", POOL, 512)]
    for step, failed in enumerate((12, 2048, None), 1):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(5924))
            cpu.write(CONTROLLER+508, "I", ACTIVE_HOST)
            cpu.store(HOST, b"\xa5"*12)
            cpu.store(POOL, b"\xa5"*2048)
            cpu.launch()
            cpu.fail_size = failed
            cpu.hook(cpu.symbols.get("buffer_init", 0x1E2AFD6), cpu.reject_pool)
            assertion = cpu.symbols.get("cpu_assert_debug", 0x1E003AC)
            cpu.cpu.add_breakpoint(assertion)
            cpu.stops += (assertion,)
        require(deliver(START) == allocations[:step], "No HCI reset after a failed allocation")
        for cpu in pair.both:
            require(cpu.cpu.pc == cpu.stops[-1], "Host startup assertion")
            spin = cpu.cpu.get_reg("rets")
            cpu.cpu.pc = spin
            require(cpu.run(1) == 1 and cpu.cpu.pc == spin, "Fatal host wait loop")
            require(cpu.read(CONTROLLER+504, "B") == (0,), "Incomplete host stays inactive")
            require(cpu.read(CONTROLLER+508, "I") == (0 if step == 1 else HOST,),
                    "Host allocation published")
            expected = b"\xa5"*12 if step == 1 else pack("<III", POOL if step == 3 else 0, 0, 0)
            require(cpu.load(HOST, 12) == expected, "Incomplete host allocation")
            require(cpu.load(POOL, 2048) == (bytes(2048) if step == 3 else b"\xa5"*2048),
                    "Only a successful allocation clears the arena")
    return pair.results()


def compare_inbox(elf, app):
    """Drive H4, the task queue and the host together, including packet ownership."""
    from diff_tasks import boot
    from memory import Stacks

    class InboxMachine(Stacks):
        ordered_windows = ((CONTROLLER, 5924), (HOST, 12), (POOL, 2048), (PACKET, 128),
                           (HOST_INBOX, 32))

    pair = boot(elf, app, InboxMachine)
    pair.windows += InboxMachine.ordered_windows
    name = 0x1E1486C
    expected = bytearray(b"\xa5"*32)
    pair.call("task_launch", 0x1E29986, 0x1DF0000, name)
    pair.call("buffer_init", 0x1E2AFD6, POOL, 512, result=True)
    for cpu in pair.both:
        cpu.write(CONTROLLER+508, "I", HOST)
        cpu.write(CONTROLLER+88, "B", 48)
        cpu.write(CONTROLLER+92, "B", 18)
        cpu.write(HOST, "III", POOL, POOL, 2)
        cpu.write(0xE570, "I", cpu.symbols.get("h4_controller", 0x1E17BE8))
        cpu.store(HOST_INBOX, expected)

    # Events are copied to the pool. Changing the source must not affect
    # the mode change already queued for the host.
    for cpu in pair.both:
        cpu.write(PACKET, "8B", 0x14, 6, 0, 48, 0, 2, 16, 0)
    pair.call("transport_send", 0x1E17EA4, 4, PACKET, 8)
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
        pair.call("transport_send", 0x1E17EA4, 2, data, 0x10000+24)
        for cpu in pair.both:
            cpu.write(data+6, "H", 0x100 + handle)
        mail.append((ACL, data, 24))

    signal = PACKET+112
    for cpu in pair.both:
        cpu.write(PACKET+96, "I", signal)
    require(not pair.call("task_post", 0x259E, name, STOP, 1, PACKET+96, result=True),
            "Queue host stop")
    mail.append((STOP, signal))

    for cpu in pair.both:
        cpu.notices = []
        for symbol, address in (("classic_release_acl", 0x1E20B66), ("le_release_acl", 0x1E1A880),
                                ("semaphore_post", 0x1EF2), ("task_delay", 0x1908)):
            cpu.hook(cpu.symbols.get(symbol, address),
                     lambda value, *_, m=cpu, tag=symbol: m.notices.append((tag, value)))
        cpu.stops = start_host(cpu)
        require(cpu.cpu.r[0] == HOST_INBOX, "Inbox below the H4 workspaces")

    for item in mail:
        pack_into("<" + "I"*len(item), expected, 0, *item)
        for cpu in pair.both:
            cpu.resume(cpu.cpu.pc, 50000, cpu.stops)
            require(cpu.cpu.pc in cpu.stops and cpu.cpu.r[0] == HOST_INBOX, "Host mailbox wait")
            require(cpu.load(HOST_INBOX, 32) == expected, "Posted words and untouched inbox tail")
            require(cpu.cpu.get_reg("sp") == HOST_STACK_TOP - HOST_FRAME, "H4 wait frame")
        pair.check("host_task")
    require(pair.factory.read(CONTROLLER+47, "B") == (2,), "Copied sniff interval")
    require(pair.factory.read(CONTROLLER+216, "H") == (0x130,), "Classic ACL channel")
    require(pair.factory.read(CONTROLLER+204, "H") == (0x150,), "LE ACL channel")
    for cpu in pair.both:
        require(cpu.notices == [("classic_release_acl", PACKET+32), ("le_release_acl", PACKET+64),
                                ("semaphore_post", signal), ("task_delay", 10000)],
                "ACL releases and host stop")
    return pair.results()


def compare_acl(elf, app):
    # Each message reuses the same nested ACL frame. Compare all bytes
    # from the feature slot to the history record, including the gap
    # after the transfer buffer. The decoder has a private write header.
    frame = HOST_STACK_TOP - HOST_FRAME - ACL_FRAME
    pair = KernelPair(elf, app, ((CONTROLLER, 6712), (PACKET, 256), (0x2962, 1),
                                 (frame+3, 75)), AclHost)
    for cpu in pair.both:
        cpu.launch(acl_only=True)
        cpu.store(frame, b"\x39"*78)
        cpu.write(CONTROLLER+88, "B", 48)
        cpu.write(CONTROLLER+1326, "B", 1)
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
        require(cpu.load(0x299c+45, 2) == b"\x24\x33", "Host task to motor feedback")
    # The host's own spill area fixes the address of the nested record
    # buffer. A missing or short record reuses its previous bytes.
    history_slot = frame + 78
    address = b"ABCDEF"
    identity = bytes(range(16))
    rng = Random(104)
    for prefix in (b"", b"\x55", b"\x55\x03" + rng.randbytes(PEER-1)):
        prior = b"\x55\x07" + rng.randbytes(HISTORY_SIZE-2)
        for pdu in (b"\x08" + identity, b"\x09\x01" + address):
            packet = pack("<4H", 0x2050, len(pdu)+4, len(pdu), SECURITY) + pdu
            for cpu in pair.both:
                cpu.store(PACKET, packet)
                cpu.history_prefix = prefix
                if pdu[0] == 9:
                    cpu.store(history_slot, prior)
                cpu.deliver(ACL, argument=PACKET, length=len(packet))
            pair.check("host_task")
        expected = bytearray(prefix + prior[len(prefix):])
        expected[1] += 1
        start = 2 + PEER*expected[1]
        expected[start:start+PEER] = address + identity + pair.factory.load(CONTROLLER+5890, 16)
        for cpu in pair.both:
            require(cpu.events == [("read", HISTORY, history_slot, HISTORY_SIZE),
                                   ("write", HISTORY, history_slot, expected),
                                   ("le release", PACKET)], "Host task update after short read")

    # Read the handle through an observable window. Return a different
    # packet for the first byte read by the dispatcher. Only pool ownership
    # follows the handle from before the handoff.
    window = 0x30000
    for owner, routed in ((48, 48), (79, 80), (80, 48), (0x130, 48), (0x130, 80)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+216, "H", 0)
            cpu.write(CONTROLLER+204, "H", 0)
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
            channel = 216 if routed == 48 else 204
            require(cpu.read(CONTROLLER+channel, "H") == (0x1ff,), "Dispatch the new handle")
        pair.check("host_task")
    return pair.results()


class HeaderObserver(Host):
    # Observe the bytes that other tasks read, including the unmasked handle.
    def run(self, count):
        steps = super().run(1)
        snapshot = self.load(CONTROLLER, 218)
        for offset in self.offsets:
            if snapshot[offset] != self.previous[offset]:
                self.changes.append((offset, snapshot[offset]))
                if self.replace == offset:
                    self.store(self.destination, self.replacement)
                    self.replace = None
        self.previous = snapshot
        return steps


def compare_headers(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 218), (PACKET, 16)), HeaderObserver)
    for handle in (0xa030, 0xb051):
        classic = handle & 255 == 48
        # An unrecognized CID and opcode keep the observation to the header.
        data = pack("<4H", handle, 12, 8, 0x1234) + bytes.fromhex("ff 42 56 78 9a bc de f0")
        classic_fields = (216, 217, 93, 190, 191)
        le_fields = (204, 205, 194, 195, 210, 211, 212, 213, 214, 215)
        cases = [(None, 0, b"")]
        if classic:
            cases.extend([(216, PACKET+7, b"Z"), (190, PACKET+13, b"Q")])
        else:
            cases.extend([(204, PACKET+7, b"Z"), (204, PACKET, b"P"), (194, PACKET+1, b"Q"),
                          (194, CONTROLLER+204, b"xy"), (210, PACKET+9, b"abcd"),
                          (214, PACKET+12, b"T")])
        for trigger, destination, replacement in cases:
            for cpu in pair.both:
                cpu.store(CONTROLLER, bytes(218))
                cpu.write(CONTROLLER+88, "B", 48)
                cpu.store(PACKET, data)
                cpu.previous = cpu.load(CONTROLLER, 218)
                cpu.offsets = classic_fields if classic else le_fields
                cpu.changes = []
                cpu.replace, cpu.destination, cpu.replacement = trigger, destination, replacement
            pair.call("host_acl", 0x1E10B7E, PACKET, len(data))
            a, b = pair.both
            require(a.replace is None and b.replace is None, "ACL header observation reached")
            require(a.changes == b.changes, f"Header writes at {trigger}: {a.changes} != {b.changes}")
            if trigger is None:
                if classic:
                    expected = list(zip(classic_fields, b"\x34\x12\x42\x9a\xbc"))
                else:
                    expected = list(zip(le_fields[:4], b"\x34\x12\x51\xb0"))
                    expected.append((195, 0))
                    expected.extend(zip(le_fields[4:], b"\x34\x12\x42\x56\x78\x9a"))
                require(a.changes == expected, f"Factory ACL header stores: {a.changes}")
    return pair.results()
