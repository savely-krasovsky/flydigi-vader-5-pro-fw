"""Exercise the TWS channel callbacks without assuming the board enables them."""

from struct import pack

from addresses import at, field, size
from board import CONTROLLER, controller
from events import CURRENT, DISPATCHER
from machine import require
from memory import Stacks
from test_diff_acl_receive import enqueue, prepare
from test_diff_classic_clock import CLOCK, SLOTS, fire
from test_diff_discovery import DESCRIPTOR, READY, DiscoveryPort
from test_diff_event import QUEUE_SIZE, read
from test_diff_exchange import FRAMES, radio_frame
from test_diff_kernel import KernelPair
from test_diff_radio_rx import notification
from test_diff_sniff import FIRST, LINKS, classic, pop, radio_link, setup as connect
from test_diff_tasks import boot

DATA, OUTPUT = 0x18300, 0x18380
KEYS = controller("tws_keys")
SBC, STATE, BANK = at("sbc_messages"), at("sbc_state"), at("sbc_bank")


# The part of the Controller with the state of the TWS link, up to its media pool.
LINK_STATE = (controller("before_tws_role"),
              field("Controller.tws_tx") + 4 - field("Controller.before_tws_role"))


class KeySync(Stacks):
    ordered_windows = ((controller("vm_busy"), 8), (controller("timer_id"), 4), (KEYS, 32),
                       (DATA, 192))


def switch_key_bank(cpu, bank, length):
    """Publish a replacement length immediately after the real unlock returns."""
    unlock = cpu.symbols["interrupt_unlock"]

    def complete(*_):
        core = cpu.cpu
        ret = core.get_reg("rets")
        core.add_breakpoint(ret)
        require(cpu.resume(unlock, 100, (ret,)) == ret, "TWS key unlock")
        core.del_breakpoint(ret)
        cpu.write(controller("tws_key_bank"), "B", bank ^ 1)
        cpu.write(controller(f"tws_key_length[{bank}]"), "B", length)

    cpu.hook(unlock, complete)


def test_keys(elf, app):
    pair = boot(elf, app, KeySync)
    pair.windows += ((DISPATCHER, size("events")), (CURRENT, size("SystemEvent")),
                     *KeySync.ordered_windows)
    pair.call("event_queue_create", result=True, budget=30000)
    queue, = pair.factory.read(at("events", "queue"), "I")
    pair.windows += ((queue, QUEUE_SIZE),)
    pair.call("tws_keys_event", 0, 22)
    pair.call("tws_keys_sent", 0)
    pair.call("tws_keys_build", 0, OUTPUT, 0, result=True)
    for cpu in pair.both:
        cpu.store(KEYS, bytes(range(32)))
        cpu.write(controller("tws_key_length"), "BB", 16, 8)
        cpu.store(DATA, bytes([1, 2, 40, 3, 50])+bytes(12))
    for bank, count in ((0, 16), (1, 8)):
        length = pair.call("tws_keys_exchange", 0, DATA, 17, OUTPUT, result=True)
        expected = bytes([bank+1])+bytes(range(16*bank, 16*bank+count))
        require(length == count+1 and pair.factory.load(OUTPUT, length) == expected, "Key frame")
        pair.call("tws_keys_sent", 0)
    for action, key in ((2, 40), (3, 50)):
        read(pair, queue, pack("<B3xIxBB9x", 1, 0x54575300, action, key))
    read(pair, queue, b"")
    for cpu in pair.both:
        cpu.write(DATA, "B", 2)
    pair.call("tws_keys_exchange", 0, DATA, 9, 0, result=True)
    read(pair, queue, pack("<B3xIxBB9x", 1, 0x54575300, 2, 40))
    pair.call("tws_keys_exchange", 0, 0, 0, OUTPUT, result=True)
    pair.call("tws_keys_event", 0, 21)

    # The sequence and payload use the masked snapshot. The result uses a
    # fresh length from the same bank, even after its selector has changed.
    for bank, count, replacement in ((0, 16, 0), (1, 8, 16), (0, 0, 8)):
        for cpu in pair.both:
            cpu.store(OUTPUT, bytes([0xA5])*18)
            cpu.write(controller("tws_key_tx"), "BB", 7, bank)
            cpu.write(controller("tws_key_length"), "BB", 4, 4)
            cpu.write(controller(f"tws_key_length[{bank}]"), "B", count)
            switch_key_bank(cpu, bank, replacement)
        length = pair.call("tws_keys_build", 0, OUTPUT, 0, result=True)
        require(length == (replacement+1 if replacement else 0), "Live TWS bank length")
        packet = bytes([7])+bytes(range(16*bank, 16*bank+count)) if count else b""
        require(pair.factory.load(OUTPUT, 18) == packet.ljust(18, b"\xa5"), "TWS key snapshot")
    return pair.results()


def test_sbc(elf, app):
    pair = KernelPair(elf, app, ((DATA, 192), (SBC, size("sbc_messages")), (STATE, 1), (BANK, 1)))
    pair.call("tws_sbc_sent", 0)
    pair.call("tws_sbc_build", 0, OUTPUT, 0, result=True)
    for seq, length in enumerate((0, 1, 8, 9, 31, 32)):
        command = (seq+9) & 15
        flags = 1 | ((seq & 1) << 2) | (command << 3) | (length << 7)
        for cpu in pair.both:
            cpu.store(at("sbc_messages", f"[{seq & 1}]"), pack("<I", flags)+bytes(range(32)))
            cpu.write(DATA, "B3xB", seq & 1, 0x40 | seq)
        count = pair.call("tws_sbc_exchange", 0, DATA, 5, OUTPUT, result=True)
        require(count == length+4 and pair.factory.load(OUTPUT, count) ==
                bytes((command, seq & 1, 0, 0))+bytes(range(length)), "SBC channel format")
        pair.call("tws_sbc_sent", 0)
        pair.call("tws_sbc_event", 0, seq+33)
    pair.call("tws_sbc_exchange", 0, 0, 0, 0, result=True)
    for event in (35, 36, 37, 38, 0x124, 0xffffff25):
        for cpu in pair.both:
            cpu.write(STATE, "B", 0x81)
        pair.call("tws_sbc_event", 0, event)
        expected = 0 if event in (36, 37) else 0x81
        require(pair.factory.read(STATE, "B") == (expected,), "SBC state reset events")

    # The two callbacks ignore some parameters on this board. Capture
    # their public ABI independently of their effects on the SBC banks.
    for cpu in pair.both:
        def receive(link, data, length, _, cpu=cpu):
            cpu.events.append(("receive", link, data, length))
            return 0

        def build(link, output, option, _, cpu=cpu):
            cpu.events.append(("build", link, output, option))
            return 4

        cpu.hook(cpu.symbols["tws_sbc_receive"], receive)
        cpu.hook(cpu.symbols["tws_sbc_build"], build)
    count = pair.call("tws_sbc_exchange", FIRST, DATA, 5, OUTPUT, result=True)
    for cpu in pair.both:
        require(count == 4 and
                cpu.events == [("receive", cpu.at(FIRST), DATA, 5),
                                           ("build", cpu.at(FIRST), OUTPUT, 0)],
                "Preserve the SBC connection across receive and reply")
    return pair.results()


def check_channels(pair):
    # Resolve callbacks by name in both links. The layout matcher also
    # verifies all raw pointers at their factory addresses.
    targets = {0: 0}
    for name, address in pair.factory.symbols.items():
        if name.startswith("tws_"):
            targets[address] = pair.rebuilt.symbols.get(name)
    table, entry = at("tws_channels"), size("TwsChannel")
    require(pair.rebuilt.symbols["tws_channels_end"] == pair.rebuilt.at(table) + 10*entry,
            "TWS registry extent")
    for index in range(10):
        tag, *callbacks = pair.factory.read(table + entry*index, "7I")
        actual = pair.rebuilt.read(pair.rebuilt.at(table) + entry*index, "7I")
        require(actual == (tag, *(targets[pc] for pc in callbacks)), f"TWS channel {index}")


def test_link(elf, app):
    class LinkSync(DiscoveryPort):
        # Include the repeat count, the eSCO countdown and the controller
        # through the last word of the repeat state.
        ordered_windows = (*DiscoveryPort.ordered_windows,
                           (at("tws_repeats"), 4), (at("tws_esco_countdown"), 4),
                           (CONTROLLER, field("Controller.tws_link_hash") + 4),
                           (LINKS, 232), (FRAMES, size("RadioFrame")),
                           (OUTPUT, size("TwsLinkState")))

        switch_control = False
        update_clock = False
        peer_words = None

        def run(self, count):
            if not self.switch_control:
                return super().run(count)
            steps = super().run(1)
            if self.load(OUTPUT + field("TwsLinkState.rx_enabled"), 1) != b"\xa5":
                # The two enable bits come from separate reads of the
                # same hardware halfword. Only TX is set at the second.
                self.write(radio_frame("link_control[0]"), "H", 0x0080)
                self.switch_control = False
            return steps

        def mmio(self, address, width, write, value):
            if self.peer_words and address == self.peer_words[0][0]:
                _, word = self.peer_words.pop(0)
                require(width == 2 and not write, "Peer clock sample")
                return word
            if self.update_clock and address == CLOCK and not write:
                # The supervision timestamp has already been sampled.
                self.write(radio_link("supervision_start"), "I", self.regs[CLOCK])
                self.update_clock = False
            return super().mmio(address, width, write, value)

    pair = connect(elf, app, LinkSync)
    check_channels(pair)
    payload = OUTPUT
    pair.windows += ((controller("tws_link_pending"), 8), (at("tws_repeats"), 1),
                     (at("tws_esco_countdown"), 1))
    for cpu in pair.both:
        cpu.regs[CLOCK] = 1600
        cpu.write(radio_link("afh_timer"), "B", 255)
        cpu.write(radio_link("supervision_start"), "I", 0)
        cpu.write(radio_link("link_clock"), "I", 64)
        cpu.store(radio_link("channel_map"), bytes(range(10)))
        cpu.write(radio_frame("mode"), "BB", 8, 64)
        cpu.write(radio_frame("link_control[0]"), "H", 0x8000)
        cpu.switch_control = cpu.update_clock = True
        cpu.store(radio_frame("key"), bytes(range(16)))
        cpu.store(payload, b"\xa5"*44)

    def build(option):
        return pair.call("tws_link_build", FIRST, payload, option, result=True)

    require(build(0) == 44, "Initial link state")
    require(pair.factory.load(payload, 44) ==
            pack("<4BHH10sh16sII", 1, 1, 1, 1, 2, 0, bytes(range(10)), 0, bytes(range(16)), 64, 0),
            "Link state on the wire")
    for cpu in pair.both:
        require(not cpu.switch_control and not cpu.update_clock, "TWS link sample boundaries")
        cpu.write(radio_frame("link_control[0]"), "H", 0x8080)
        cpu.write(radio_link("supervision_start"), "I", 0)
    require(build(1) == 44, "Repeat pending data")
    for _ in range(29):
        require(not build(0), "Suppress unchanged state")
    require(build(0) == 44, "Periodic refresh")
    for cpu in pair.both:
        cpu.write(radio_frame("mode"), "B", 0)
    require(build(0) == 44 and pair.factory.read(payload, "B") == (0,),
            "A mode change sends a new state immediately")
    require(build(1) == 44 and not build(0) and not build(1),
            "A normal poll retires the pending repeat")
    for pending in (0, 1, 2, 0x80, 0xff):
        for cpu in pair.both:
            cpu.write(controller("tws_link_pending"), "B", pending)
        for option in (1, 2, 0x80000000, 0xffffffff):
            require(build(option) == (44 if pending else 0), "Full-width TWS repeat request")
            require(pair.factory.read(controller("tws_link_pending"), "B") == (pending,),
                    "Keep pending byte")
        require(not build(0) and pair.factory.read(controller("tws_link_pending"), "B") == (0,),
                "Retire the pending state on the next normal poll")
    for cpu in pair.both:
        cpu.write(classic("esco"), "I", DATA)
        cpu.write(at("tws_esco_countdown"), "B", 12)
    require(not build(1), "Skip eSCO repetition")
    for n in range(12):
        require(build(0) == (44 if n in (1, 6, 11) else 0), "eSCO countdown")
    require(not build(0), "Countdown complete")
    for count in (1, 4, 5, 6, 127, 128, 251, 255):
        for cpu in pair.both:
            cpu.write(at("tws_esco_countdown"), "B", count)
        require(not build(1) and pair.factory.read(at("tws_esco_countdown"), "B") == (count,),
                "A repeated request must leave the eSCO countdown alone")
        require(build(0) == (44 if (count - 1) % 5 == 0 else 0), "Unsigned eSCO interval")
        require(pair.factory.read(at("tws_esco_countdown"), "B") == (count - 1,),
                "One eSCO tick per request")
    for cpu in pair.both:
        cpu.write(classic("esco"), "I", 0)
        cpu.write(at("tws_esco_countdown"), "B", 0)
        cpu.store(radio_frame("key"), bytes(16))
        cpu.store(payload + field("TwsLinkState.afh"), bytes(3))
    samples = ((0, 2, 4, 0), (1600, 2, 24, 0), (2200, 1, 86, 1400), (2400, 2, 86, 1400),
               (4000, 0, 68, 4000))
    for index, (now, age, instant, expected) in enumerate(samples):
        edr, rx, tx = index & 1, index >> 1 & 1, 1 - (index & 1)
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(payload, "4B", edr, 0, rx, tx)
            cpu.write(payload + field("TwsLinkState.supervision"), "H", age)
            cpu.write(payload + field("TwsLinkState.instant"), "I", instant)
        pair.call("tws_link_exchange", FIRST, payload, 44, 0, result=True)
        require(pair.factory.read(radio_link("supervision_start"), "I") == (expected,),
                "Peer supervision can advance the local reference but cannot rewind it")
        require(pair.factory.read(radio_frame("mode"), "B")[0] & 8 == edr << 3, "Restore EDR mode")
        mode = rx << 15 | tx << 7
        require(all(word & 0x8080 == mode
                    for word in pair.factory.read(radio_frame("link_control"), "HH")),
                "Restore both link control words")
    require(pair.factory.load(radio_frame("key"), 16) == bytes(range(16)),
            "State restored to exchange RAM")

    # This board has no sibling link. The local state builder always sends
    # zero offset. For an incoming nonzero offset the controller reads the
    # frame pointer of a link at address zero, inside the RAM copy of p33_read. Leave it intact
    # and model just the three reads from the resulting unmapped address.
    for offset, delta, phase, adjustment, expected, bit in (
            (0x123456, 1, 624, 0, 0x123457, 624),
            (0x123456, 1, 624, 1, 0x123456, 0),
            (0x123456, 2, 0xfc00 | 624, 2, 0x123457, 1),
            (0x07ffffff, 1, 4, -4, 0, 0),
            (0, 0xffffffff, 20, -5, 0xffffffff, 15)):
        for cpu in pair.both:
            peer, = cpu.read(field("RadioLink.frame"), "I")
            cpu.peer_words = [(peer + field("RadioFrame.clock_offset_high"), offset >> 16),
                              (peer + field("RadioFrame.clock_offset_low"), offset & 0xffff),
                              (peer + field("RadioFrame.bit_offset"), phase)]
            cpu.write(payload + field("TwsLinkState.phase"), "h", adjustment)
            cpu.write(payload + field("TwsLinkState.offset"), "I", delta)
        pair.call("tws_link_exchange", FIRST, payload, 44, 0, result=True)
        for cpu in pair.both:
            require(not cpu.peer_words, "Read both clock words and phase")
            require(cpu.read(radio_frame("clock_offset_low"), "I4xH") == (expected, bit),
                    "TWS slot adjustment")

    pair.call("tws_slot_build", FIRST, payload, 0, result=True)
    pair.call("tws_slot_exchange", FIRST, payload, 0, payload, result=True)
    # The active flag spans the full word and the opcode spans both bytes.
    for active, code in ((0, 92), (1, 30), (1, 0x15c), (1, 92), (1 << 31, 92), (1, 62)):
        for cpu in pair.both:
            cpu.write(payload, "IHH", active, code, 0xffff)
        pair.call("tws_slot_receive", FIRST, payload, 6)
        if active and code == 92:
            require(pop(pair, LINKS) == bytes([8, 46, 30]), "Reject slot request")
    return pair.results()


def test_power(elf, app):
    ticks, sequence = at("tws_power_ticks"), at("tws_call_sequence")
    pair = KernelPair(elf, app,
                      ((ticks, 2), (sequence, 1), (DATA, 192), (controller("tws_power_samples"), 1),
                                 (controller("tws_power_balance"), 1)))
    for counter in (0, 1, 998, 999, 1000, 0xffff):
        for length in (0, 2):
            for output in (0, OUTPUT):
                for cpu in pair.both:
                    cpu.write(ticks, "H", counter)
                    cpu.store(OUTPUT, b"abc")
                count = pair.call("tws_power_exchange", 0, DATA, length, output, result=True)
                expected = output and (length or (counter+1) % 65536 >= 1000)
                require(count == (2 if expected else 0), "Power response period")
    for sample in (0, 9, 10, 11, 255, 256, 65535, 10, 0):
        for cpu in pair.both:
            cpu.write(DATA, "H", sample)
        pair.call("tws_power_receive", 0, DATA, 2)
        pair.call("tws_power_build", 0, OUTPUT, 0, result=True)
    require(pair.factory.read(controller("tws_power_balance"), "B") == (0,),
            "Low power resets balance")

    pair.call("tws_call_sent", 0)
    pair.call("tws_call_build", 0, OUTPUT, 0, result=True)
    require(pair.rebuilt.symbols["tws_calls_begin"] == pair.rebuilt.symbols["tws_calls_end"],
            "No registered calls")
    for ids, expected in (((1, 5, 9), 9), ((9, 8, 2), 9), ((1, 255, 0), 0), ((13,), 13), ((), 13)):
        data = b"".join(pack("<B3xIII", i, 2, 0, 20) for i in ids)
        for cpu in pair.both:
            if data:
                cpu.store(DATA, data)
        pair.call("tws_call_exchange", 0, DATA, len(data), OUTPUT, result=True)
        require(pair.factory.read(sequence, "B") == (expected,), "Sequence history")
    for code in (21, 22):
        pair.call("tws_call_event", 0, code)
    require(pair.factory.read(sequence, "B") == (0,), "Call history reset")
    return pair.results()


def test_media(elf, app):
    pair = connect(elf, app)
    check_channels(pair)
    head, pool, frames = at("tws_media_queue"), 0x19000, 0x19400
    data, length, sent, acknowledged = (
        size("ReceivePacket") + field(f"MediaFrame.{name}")
        for name in ("data", "length", "sent", "acknowledged"))
    require(pair.factory.read(controller("tws_tx"), "I") == (0,), "No media pool at startup")
    pair.windows += ((head, 8), (pool, 2048), LINK_STATE)
    pair.call("buffer_init", pool, 1024, result=True)
    for cpu in pair.both:
        cpu.write(controller("tws_tx"), "I", pool)
        cpu.write(DATA, "B", 1)
        cpu.store(OUTPUT, b"\x5a"*8)
    space = pair.call("tws_tx_space", result=True)
    require(not pair.call("tws_tx_alloc", space, result=True), "Oversized frame")
    pair.call("tws_media_build", 0, OUTPUT, 0, result=True)
    pair.call("tws_media_sent", 0)
    pair.call("tws_media_receive", 0, DATA, 1)
    require(pair.factory.read(controller("tws_requests"), "B") == (4,), "Media polling")
    for cpu in pair.both:
        cpu.write(DATA, "B", 0)
        cpu.write(controller("tws_requests"), "B", 0)
    nodes = [frames+128*i for i in range(4)]
    for seq, node in enumerate(nodes):
        for cpu in pair.both:
            cpu.write(node+length, "H2xB3x", 20, seq)
            cpu.store(node+data, bytes(range(seq, seq+20)))
        pair.call("tws_list_append", node, head)
    for cpu in pair.both:
        cpu.write(frames+length, "H", space)
    pair.call("tws_media_receive", 0, DATA, 1)
    require(pair.factory.read(controller("tws_requests"), "B") == (0,), "Window must fit")
    # The disabled link releases a freshly cleared list node. Watch the
    # writes through its two zero links in isolated emulator RAM.
    pair.windows += ((0, 8),)
    for cpu in pair.both:
        cpu.store(0, b"\x55"*8)
        cpu.write(frames+length, "H", 20)
        cpu.write(OUTPUT+4, "I", pool+64)
    pair.call("tws_media_receive", 0, DATA, 1)
    require(pair.factory.load(0, 8) == bytes(8), "Unlinked packet release")
    require([pair.factory.load(n+sent, 1)[0] for n in nodes] == [1, 1, 1, 0], "Media window")
    for cpu in pair.both:
        cpu.write(frames+acknowledged, "B", 1)
    pair.call("tws_media_receive", 0, DATA, 1)
    require(pair.factory.read(nodes[-1]+sent, "B") == (1,), "Send final packet")
    for event in (50, 51, 52, 53):
        pair.call("tws_media_event", 0, event, OUTPUT+4)
    name = pair.address("tws_name")
    require(pair.factory.load(name.original, 4) == pair.rebuilt.load(name.linked, 4) == b"tws\0",
            "TWS task name")
    require(pair.call("task_post", name, 53, 0, 0, result=True) == 14,
            "Missing TWS task")
    n = pair.call("tws_media_exchange", 0, DATA, 1, OUTPUT, result=True)
    require(n == 2 and pair.factory.load(OUTPUT, 4) == b"\0\0ZZ", "Media reply")
    require(all(pair.factory.read(node+acknowledged, "B") == (1,) for node in nodes),
            "Acknowledge queue")
    pair.call("tws_list_join", head, head)

    # The local exchange acknowledges the whole queue. Intercept the
    # callback to distinguish a packet sequence from a task acknowledgement.
    for cpu in pair.both:
        def exchange(link, message, count, reply, cpu=cpu):
            cpu.events.append(("exchange", link, message, count, reply))
            return 2

        cpu.hook(cpu.symbols["tws_media_exchange"], exchange)
    for event in (50, 51, 52, 53, 54):
        pair.call("tws_media_event", 0, event, OUTPUT+4)
        expected = []
        if event in (51, 52):
            expected = [("exchange", 0, pool+64+field("TransmitPacket.data")+4, 1, 0)]
        elif event == 53:
            expected = [("exchange", 0, 0, 0, 0)]
        for cpu in pair.both:
            require([e for e in cpu.events if e[0] == "exchange"] == expected, "Media callback ABI")
    return pair.results()


PENDING = controller("tws_pending")


def tws_setup(elf, app):
    class TransferPort(DiscoveryPort):
        # Include both list links at the null base as well as DUT status.
        ordered_windows = ((0, 12),)

    pair = prepare(elf, app, TransferPort)
    pair.windows += (LINK_STATE,)
    for cpu in pair.both:
        cpu.write(PENDING, "II", PENDING, PENDING)
        cpu.write(controller("tws_connection"), "I", FIRST)
    return pair


def test_lmp(elf, app):
    pair = tws_setup(elf, app)
    pair.call("tws_afh_build", FIRST, OUTPUT, 0, result=True)
    pair.call("tws_afh_sent", FIRST)
    pair.call("tws_afh_exchange", FIRST, DATA, 10, OUTPUT, result=True)
    pair.call("tws_afh_receive", FIRST, DATA, 10)
    for esco in (0, 3):
        for cpu in pair.both:
            cpu.write(controller("tws_lmp_pending"), "B", 1)
            cpu.store(DATA, bytes(range(48)))
            cpu.write(classic("esco_state"), "B", esco)
        pair.call("tws_lmp_exchange", FIRST, DATA, 48, 0, result=True)
        length = pair.call("tws_lmp_build", FIRST, OUTPUT, 1, result=True)
        expected = bytearray(range(48))
        expected[37] = esco or 37
        require(length == 48 and pair.factory.load(OUTPUT, length) == expected, "LMP snapshot")
        pair.call("tws_lmp_sent", FIRST)
        require(not pair.call("tws_lmp_build", FIRST, OUTPUT, 1, result=True),
                "Snapshot consumed")
    for initiator, interval, delay in ((1, 7, 24), (0, 1, 2), (0, 11, 10)):
        for cpu in pair.both:
            cpu.write(controller("tws_role"), "BB", initiator, 0x13)
            cpu.write(controller("tws_state"), "B", 2)
            cpu.write(controller("tws_interval"), "B", interval)
            cpu.write(controller("tws_ready"), "I", READY)
            cpu.write(DATA, "I", interval)
        enqueue(pair, 2, b"first", queue=PENDING)
        enqueue(pair, 1, b"more", queue=PENDING)
        for _ in range(2):
            if initiator:
                length = pair.call("tws_lmp_build", FIRST, OUTPUT, 1, result=True)
                require(length == 4 and pair.factory.read(OUTPUT, "I") == (delay,), "Local delay")
            else:
                pair.call("tws_lmp_exchange", FIRST, DATA, 4, 0, result=True)
        require(pair.factory.read(at("baseband", "timers_used"), "B") == (1,), "One timeout")
        require(pair.factory.regs[SLOTS+4] == delay, "Timeout in slots")
        fire(pair, delay, 1)
        require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Pending packets freed")
        require(pair.factory.read(controller("tws_delay"), "I") == (0,), "Timer cleared")
        if initiator:
            require(pair.factory.read(READY + field("Queue.count"), "I") == (1,),
                    "Wake initiating task")
        else:
            notification(pair, 13)
            require(pair.factory.read(DESCRIPTOR+12, "I") == (0x13,), "Detach reason")
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0
    return pair.results()
