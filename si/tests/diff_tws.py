"""Exercise the TWS channel callbacks without assuming the board enables them."""

from pathlib import Path
from struct import pack

from board import CONTROLLER
from diff_event import read
from diff_kernel import KernelPair
from diff_tasks import boot
from events import CURRENT, DISPATCHER
from machine import require
from memory import Stacks

DATA, OUTPUT = 0x18300, 0x18380
KEYS = CONTROLLER+1216
SBC, STATE, BANK = 0x6E70, 0x6EB8, 0x72FC


class KeySync(Stacks):
    ordered_windows = ((CONTROLLER+80, 8), (CONTROLLER+172, 4), (KEYS, 32), (DATA, 192))


def switch_key_bank(cpu, bank, length):
    """Publish a replacement length immediately after the real unlock returns."""
    unlock = cpu.symbols.get("interrupt_unlock", 0xD70)

    def complete(*_):
        core = cpu.cpu
        ret = core.get_reg("rets")
        core.add_breakpoint(ret)
        require(cpu.resume(unlock, 100, (ret,)) == ret, "TWS key unlock")
        core.del_breakpoint(ret)
        cpu.write(CONTROLLER+84, "B", bank ^ 1)
        cpu.write(CONTROLLER+174+bank, "B", length)

    cpu.hook(unlock, complete)


def compare_keys(elf, app):
    pair = boot(elf, app, KeySync)
    pair.windows += ((DISPATCHER, 36), (CURRENT, 20), *KeySync.ordered_windows)
    pair.call("event_queue_create", 0x1E2A0C2, result=True, budget=30000)
    queue, = pair.factory.read(DISPATCHER+16, "I")
    pair.windows += ((queue, 292),)
    pair.call("tws_keys_event", 0x1E29708, 0, 22)
    pair.call("tws_keys_sent", 0x1E2966C, 0)
    pair.call("tws_keys_build", 0x1E29624, 0, OUTPUT, 0, result=True)
    for cpu in pair.both:
        cpu.store(KEYS, bytes(range(32)))
        cpu.write(CONTROLLER+174, "BB", 16, 8)
        cpu.store(DATA, bytes([1, 2, 40, 3, 50])+bytes(12))
    for bank, size in ((0, 16), (1, 8)):
        length = pair.call("tws_keys_exchange", 0x1E296EE, 0, DATA, 17, OUTPUT, result=True)
        expected = bytes([bank+1])+bytes(range(16*bank, 16*bank+size))
        require(length == size+1 and pair.factory.load(OUTPUT, length) == expected, "Key frame")
        pair.call("tws_keys_sent", 0x1E2966C, 0)
    for action, key in ((2, 40), (3, 50)):
        read(pair, queue, pack("<B3xIxBB9x", 1, 0x54575300, action, key))
    read(pair, queue, b"")
    for cpu in pair.both:
        cpu.write(DATA, "B", 2)
    pair.call("tws_keys_exchange", 0x1E296EE, 0, DATA, 9, 0, result=True)
    read(pair, queue, pack("<B3xIxBB9x", 1, 0x54575300, 2, 40))
    pair.call("tws_keys_exchange", 0x1E296EE, 0, 0, 0, OUTPUT, result=True)
    pair.call("tws_keys_event", 0x1E29708, 0, 21)

    # The sequence and payload use the masked snapshot. The result uses a
    # fresh length from the same bank, even after its selector has changed.
    for bank, count, replacement in ((0, 16, 0), (1, 8, 16), (0, 0, 8)):
        for cpu in pair.both:
            cpu.store(OUTPUT, bytes([0xA5])*18)
            cpu.write(CONTROLLER+83, "BB", 7, bank)
            cpu.write(CONTROLLER+174, "BB", 4, 4)
            cpu.write(CONTROLLER+174+bank, "B", count)
            switch_key_bank(cpu, bank, replacement)
        size = pair.call("tws_keys_build", 0x1E29624, 0, OUTPUT, 0, result=True)
        require(size == (replacement+1 if replacement else 0), "Live TWS bank length")
        packet = bytes([7])+bytes(range(16*bank, 16*bank+count)) if count else b""
        require(pair.factory.load(OUTPUT, 18) == packet.ljust(18, b"\xa5"), "TWS key snapshot")
    return pair.results()


def compare_sbc(elf, app):
    from diff_sniff import FIRST

    pair = KernelPair(elf, app, ((DATA, 192), (SBC, 73), (BANK, 1)))
    pair.call("tws_sbc_sent", 0x1E29366, 0)
    pair.call("tws_sbc_build", 0x1E29306, 0, OUTPUT, 0, result=True)
    for seq, length in enumerate((0, 1, 8, 9, 31, 32)):
        command = (seq+9) & 15
        flags = 1 | ((seq & 1) << 2) | (command << 3) | (length << 7)
        for cpu in pair.both:
            cpu.store(SBC+36*(seq & 1), pack("<I", flags)+bytes(range(32)))
            cpu.write(DATA, "B3xB", seq & 1, 0x40 | seq)
        size = pair.call("tws_sbc_exchange", 0x1E293A6, 0, DATA, 5, OUTPUT, result=True)
        require(size == length+4 and pair.factory.load(OUTPUT, size) ==
                bytes((command, seq & 1, 0, 0))+bytes(range(length)), "SBC channel format")
        pair.call("tws_sbc_sent", 0x1E29366, 0)
        pair.call("tws_sbc_event", 0x1E293BE, 0, seq+33)
    pair.call("tws_sbc_exchange", 0x1E293A6, 0, 0, 0, 0, result=True)
    for event in (35, 36, 37, 38, 0x124, 0xffffff25):
        for cpu in pair.both:
            cpu.write(STATE, "B", 0x81)
        pair.call("tws_sbc_event", 0x1E293BE, 0, event)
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

        cpu.hook(cpu.symbols.get("tws_sbc_receive", 0x1E29396), receive)
        cpu.hook(cpu.symbols.get("tws_sbc_build", 0x1E29306), build)
    size = pair.call("tws_sbc_exchange", 0x1E293A6, FIRST, DATA, 5, OUTPUT, result=True)
    for cpu in pair.both:
        require(size == 4 and cpu.events == [("receive", FIRST, DATA, 5), ("build", FIRST, OUTPUT, 0)],
                "Preserve the SBC connection across receive and reply")
    return pair.results()


def check_channels(pair):
    # Resolve callbacks by name in both links. The layout matcher also
    # verifies all raw pointers at their factory addresses.
    targets = {0: 0}
    layout = Path(__file__).resolve().parent / "factory/layout.map"
    for line in layout.read_text().splitlines():
        if not line.startswith("0x"):
            continue
        address, _, section, _ = line.split()
        if section.startswith(".text.tws_"):
            targets[int(address, 16)] = pair.rebuilt.symbols[section.removeprefix(".text.")]
    table = pair.rebuilt.symbols["tws_channels"]
    require(pair.rebuilt.symbols["tws_channels_end"] == table+10*28, "TWS registry extent")
    for index in range(10):
        tag, *callbacks = pair.factory.read(0x1E2972C + 28*index, "7I")
        actual = pair.rebuilt.read(table + 28*index, "7I")
        require(actual == (tag, *(targets[pc] for pc in callbacks)), f"TWS channel {index}")


def compare_link(elf, app):
    from diff_classic_clock import CLOCK
    from diff_discovery import DiscoveryPort
    from diff_exchange import FRAMES
    from diff_sniff import FIRST, LINKS, pop, setup as connect

    class LinkSync(DiscoveryPort):
        # Include the repeat count and eSCO countdown immediately before
        # the controller, through the last word of the repeat state.
        ordered_windows = (*DiscoveryPort.ordered_windows, (CONTROLLER-8, 8+572),
                           (LINKS, 232), (FRAMES, 180), (OUTPUT, 44))

        switch_control = False
        update_clock = False
        peer_words = None

        def run(self, count):
            if not self.switch_control:
                return super().run(count)
            steps = super().run(1)
            if self.load(OUTPUT+2, 1) != b"\xa5":
                # The two enable bits come from separate reads of the
                # same hardware halfword. Only TX is set at the second.
                self.write(FRAMES+32, "H", 0x0080)
                self.switch_control = False
            return steps

        def mmio(self, address, width, write, value):
            if self.peer_words and address == self.peer_words[0][0]:
                _, word = self.peer_words.pop(0)
                require(width == 2 and not write, "Peer clock sample")
                return word
            if self.update_clock and address == CLOCK and not write:
                # The supervision timestamp has already been sampled.
                self.write(LINKS+60, "I", self.regs[CLOCK])
                self.update_clock = False
            return super().mmio(address, width, write, value)

    pair = connect(elf, app, LinkSync)
    check_channels(pair)
    payload = OUTPUT
    pair.windows += ((CONTROLLER+564, 8), (0x7308, 5))
    for cpu in pair.both:
        cpu.regs[CLOCK] = 1600
        cpu.write(LINKS+9, "B", 255)
        cpu.write(LINKS+60, "I", 0)
        cpu.write(LINKS+100, "I", 64)
        cpu.store(LINKS+29, bytes(range(10)))
        cpu.write(FRAMES+12, "BB", 8, 64)
        cpu.write(FRAMES+32, "H", 0x8000)
        cpu.switch_control = cpu.update_clock = True
        cpu.store(FRAMES+60, bytes(range(16)))
        cpu.store(payload, b"\xa5"*44)

    def build(option):
        return pair.call("tws_link_build", 0x1E28774, FIRST, payload, option, result=True)

    require(build(0) == 44, "Initial link state")
    require(pair.factory.load(payload, 44) ==
            pack("<4BHH10sh16sII", 1, 1, 1, 1, 2, 0, bytes(range(10)), 0, bytes(range(16)), 64, 0),
            "Link state on the wire")
    for cpu in pair.both:
        require(not cpu.switch_control and not cpu.update_clock, "TWS link sample boundaries")
        cpu.write(FRAMES+32, "H", 0x8080)
        cpu.write(LINKS+60, "I", 0)
    require(build(1) == 44, "Repeat pending data")
    for _ in range(29):
        require(not build(0), "Suppress unchanged state")
    require(build(0) == 44, "Periodic refresh")
    for cpu in pair.both:
        cpu.write(FRAMES+12, "B", 0)
    require(build(0) == 44 and pair.factory.read(payload, "B") == (0,),
            "A mode change sends a new state immediately")
    require(build(1) == 44 and not build(0) and not build(1),
            "A normal poll retires the pending repeat")
    for pending in (0, 1, 2, 0x80, 0xff):
        for cpu in pair.both:
            cpu.write(CONTROLLER+564, "B", pending)
        for option in (1, 2, 0x80000000, 0xffffffff):
            require(build(option) == (44 if pending else 0), "Full-width TWS repeat request")
            require(pair.factory.read(CONTROLLER+564, "B") == (pending,), "Keep pending byte")
        require(not build(0) and pair.factory.read(CONTROLLER+564, "B") == (0,),
                "Retire the pending state on the next normal poll")
    for cpu in pair.both:
        cpu.write(FIRST+124, "I", DATA)
        cpu.write(0x730c, "B", 12)
    require(not build(1), "Skip eSCO repetition")
    for n in range(12):
        require(build(0) == (44 if n in (1, 6, 11) else 0), "eSCO countdown")
    require(not build(0), "Countdown complete")
    for count in (1, 4, 5, 6, 127, 128, 251, 255):
        for cpu in pair.both:
            cpu.write(0x730c, "B", count)
        require(not build(1) and pair.factory.read(0x730c, "B") == (count,),
                "A repeated request must leave the eSCO countdown alone")
        require(build(0) == (44 if (count - 1) % 5 == 0 else 0), "Unsigned eSCO interval")
        require(pair.factory.read(0x730c, "B") == (count - 1,), "One eSCO tick per request")
    for cpu in pair.both:
        cpu.write(FIRST+124, "I", 0)
        cpu.write(0x730c, "B", 0)
        cpu.store(FRAMES+60, bytes(16))
        cpu.store(payload+1, bytes(3))
    samples = ((0, 2, 4, 0), (1600, 2, 24, 0), (2200, 1, 86, 1400), (2400, 2, 86, 1400),
               (4000, 0, 68, 4000))
    for index, (now, age, instant, expected) in enumerate(samples):
        edr, rx, tx = index & 1, index >> 1 & 1, 1 - (index & 1)
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(payload, "4B", edr, 0, rx, tx)
            cpu.write(payload+4, "H", age)
            cpu.write(payload+36, "I", instant)
        pair.call("tws_link_exchange", 0x1E2887C, FIRST, payload, 44, 0, result=True)
        require(pair.factory.read(LINKS+60, "I") == (expected,),
                "Peer supervision can advance the local reference but cannot rewind it")
        require(pair.factory.read(FRAMES+12, "B")[0] & 8 == edr << 3, "Restore EDR mode")
        mode = rx << 15 | tx << 7
        require(all(word & 0x8080 == mode for word in pair.factory.read(FRAMES+32, "HH")),
                "Restore both link control words")
    require(pair.factory.load(FRAMES+60, 16) == bytes(range(16)), "State restored to exchange RAM")

    # This board has no sibling link. The local state builder always sends
    # zero offset. For an incoming nonzero offset the controller reads the
    # frame pointer at 0xe4, inside the RAM copy of p33_read. Leave it intact
    # and model just the three reads from the resulting unmapped address.
    for offset, delta, phase, adjustment, expected, bit in (
            (0x123456, 1, 624, 0, 0x123457, 624),
            (0x123456, 1, 624, 1, 0x123456, 0),
            (0x123456, 2, 0xfc00 | 624, 2, 0x123457, 1),
            (0x07ffffff, 1, 4, -4, 0, 0),
            (0, 0xffffffff, 20, -5, 0xffffffff, 15)):
        for cpu in pair.both:
            peer, = cpu.read(0xe4, "I")
            cpu.peer_words = [(peer+50, offset >> 16), (peer+48, offset & 0xffff),
                              (peer+56, phase)]
            cpu.write(payload+18, "h", adjustment)
            cpu.write(payload+40, "I", delta)
        pair.call("tws_link_exchange", 0x1E2887C, FIRST, payload, 44, 0, result=True)
        for cpu in pair.both:
            require(not cpu.peer_words, "Read both clock words and phase")
            require(cpu.read(FRAMES+48, "I4xH") == (expected, bit), "TWS slot adjustment")

    pair.call("tws_slot_build", 0x1E28928, FIRST, payload, 0, result=True)
    pair.call("tws_slot_exchange", 0x1E2892C, FIRST, payload, 0, payload, result=True)
    # The active flag spans the full word and the opcode spans both bytes.
    for active, code in ((0, 92), (1, 30), (1, 0x15c), (1, 92), (1 << 31, 92), (1, 62)):
        for cpu in pair.both:
            cpu.write(payload, "IHH", active, code, 0xffff)
        pair.call("tws_slot_receive", 0x1E28930, FIRST, payload, 6)
        if active and code == 92:
            require(pop(pair, LINKS) == bytes([8, 46, 30]), "Reject slot request")
    return pair.results()


def compare_power(elf, app):
    ticks, sequence = 0x6EBA, 0x6EBC
    pair = KernelPair(elf, app, ((ticks, 3), (DATA, 192), (CONTROLLER+81, 1),
                                 (CONTROLLER+3146, 1)))
    for counter in (0, 1, 998, 999, 1000, 0xffff):
        for length in (0, 2):
            for output in (0, OUTPUT):
                for cpu in pair.both:
                    cpu.write(ticks, "H", counter)
                    cpu.store(OUTPUT, b"abc")
                size = pair.call("tws_power_exchange", 0x1E293E8, 0, DATA, length, output, result=True)
                expected = output and (length or (counter+1) % 65536 >= 1000)
                require(size == (2 if expected else 0), "Power response period")
    for sample in (0, 9, 10, 11, 255, 256, 65535, 10, 0):
        for cpu in pair.both:
            cpu.write(DATA, "H", sample)
        pair.call("tws_power_receive", 0x1E29414, 0, DATA, 2)
        pair.call("tws_power_build", 0x1E293D6, 0, OUTPUT, 0, result=True)
    require(pair.factory.read(CONTROLLER+3146, "B") == (0,), "Low power resets balance")

    pair.call("tws_call_sent", 0x1E2944E, 0)
    pair.call("tws_call_build", 0x1E2944A, 0, OUTPUT, 0, result=True)
    require(pair.rebuilt.symbols["tws_calls_begin"] == pair.rebuilt.symbols["tws_calls_end"],
            "No registered calls")
    for ids, expected in (((1, 5, 9), 9), ((9, 8, 2), 9), ((1, 255, 0), 0), ((13,), 13), ((), 13)):
        data = b"".join(pack("<B3xIII", i, 2, 0, 20) for i in ids)
        for cpu in pair.both:
            if data:
                cpu.store(DATA, data)
        pair.call("tws_call_exchange", 0x1E294DE, 0, DATA, len(data), OUTPUT, result=True)
        require(pair.factory.read(sequence, "B") == (expected,), "Sequence history")
    for code in (21, 22):
        pair.call("tws_call_event", 0x1E294E8, 0, code)
    require(pair.factory.read(sequence, "B") == (0,), "Call history reset")
    return pair.results()


def compare_media(elf, app):
    from diff_sniff import setup as classic

    pair = classic(elf, app)
    check_channels(pair)
    head, pool, frames = 0x294C, 0x19000, 0x19400
    require(pair.factory.read(CONTROLLER+3280, "I") == (0,), "No media pool at startup")
    pair.windows += ((head, 8), (pool, 2048), (CONTROLLER+3136, 148))
    pair.call("buffer_init", 0x1E2AFD6, pool, 1024, result=True)
    for cpu in pair.both:
        cpu.write(CONTROLLER+3280, "I", pool)
        cpu.write(DATA, "B", 1)
        cpu.store(OUTPUT, b"\x5a"*8)
    space = pair.call("tws_tx_space", 0x1E294F8, result=True)
    require(not pair.call("tws_tx_alloc", 0x1E28E9A, space, result=True), "Oversized frame")
    pair.call("tws_media_build", 0x1E0EC72, 0, OUTPUT, 0, result=True)
    pair.call("tws_media_sent", 0x1E0EC76, 0)
    pair.call("tws_media_receive", 0x1E0ECA4, 0, DATA, 1)
    require(pair.factory.read(CONTROLLER+3161, "B") == (4,), "Media polling")
    for cpu in pair.both:
        cpu.write(DATA, "B", 0)
        cpu.write(CONTROLLER+3161, "B", 0)
    nodes = [frames+128*i for i in range(4)]
    for seq, node in enumerate(nodes):
        for cpu in pair.both:
            cpu.write(node+32, "H2xB3x", 20, seq)
            cpu.store(node+40, bytes(range(seq, seq+20)))
        pair.call("tws_list_append", 0x1E0EC66, node, head)
    for cpu in pair.both:
        cpu.write(frames+32, "H", space)
    pair.call("tws_media_receive", 0x1E0ECA4, 0, DATA, 1)
    require(pair.factory.read(CONTROLLER+3161, "B") == (0,), "Window must fit")
    # The disabled link releases a freshly cleared list node. Watch the
    # writes through its two zero links in isolated emulator RAM.
    pair.windows += ((0, 8),)
    for cpu in pair.both:
        cpu.store(0, b"\x55"*8)
        cpu.write(frames+32, "H", 20)
        cpu.write(OUTPUT+4, "I", pool+64)
    pair.call("tws_media_receive", 0x1E0ECA4, 0, DATA, 1)
    require(pair.factory.load(0, 8) == bytes(8), "Unlinked packet release")
    require([pair.factory.load(n+38, 1)[0] for n in nodes] == [1, 1, 1, 0], "Media window")
    for cpu in pair.both:
        cpu.write(frames+39, "B", 1)
    pair.call("tws_media_receive", 0x1E0ECA4, 0, DATA, 1)
    require(pair.factory.read(nodes[-1]+38, "B") == (1,), "Send final packet")
    for event in (50, 51, 52, 53):
        pair.call("tws_media_event", 0x1E0ED62, 0, event, OUTPUT+4)
    name = pair.address(0x1E1645A, "tws_name")
    require(pair.factory.load(name.original, 4) == pair.rebuilt.load(name.linked, 4) == b"tws\0",
            "TWS task name")
    require(pair.call("task_post", 0x259E, name, 53, 0, 0, result=True) == 14,
            "Missing TWS task")
    n = pair.call("tws_media_exchange", 0x1E0EC78, 0, DATA, 1, OUTPUT, result=True)
    require(n == 2 and pair.factory.load(OUTPUT, 4) == b"\0\0ZZ", "Media reply")
    require(all(pair.factory.read(node+39, "B") == (1,) for node in nodes), "Acknowledge queue")
    pair.call("tws_list_join", 0x1E0EC60, head, head)

    # The local exchange acknowledges the whole queue. Intercept the
    # callback to distinguish a packet sequence from a task acknowledgement.
    for cpu in pair.both:
        def exchange(link, data, length, reply, cpu=cpu):
            cpu.events.append(("exchange", link, data, length, reply))
            return 2

        cpu.hook(cpu.symbols.get("tws_media_exchange", 0x1E0EC78), exchange)
    for event in (50, 51, 52, 53, 54):
        pair.call("tws_media_event", 0x1E0ED62, 0, event, OUTPUT+4)
        expected = []
        if event in (51, 52):
            expected = [("exchange", 0, pool+64+28, 1, 0)]
        elif event == 53:
            expected = [("exchange", 0, 0, 0, 0)]
        for cpu in pair.both:
            require([e for e in cpu.events if e[0] == "exchange"] == expected, "Media callback ABI")
    return pair.results()


PENDING = CONTROLLER + 3260


def tws_setup(elf, app):
    from diff_acl_receive import prepare
    from diff_discovery import DiscoveryPort
    from diff_sniff import FIRST

    class TransferPort(DiscoveryPort):
        # Include both list links at the null base as well as DUT status.
        ordered_windows = ((0, 12),)

    pair = prepare(elf, app, TransferPort)
    pair.windows += ((CONTROLLER+3136, 148),)
    for cpu in pair.both:
        cpu.write(PENDING, "II", PENDING, PENDING)
        cpu.write(CONTROLLER+3276, "I", FIRST)
    return pair


def compare_lmp(elf, app):
    from diff_acl_receive import enqueue
    from diff_classic_clock import CLOCK, fire, SLOTS, STATE as CLOCK_STATE
    from diff_discovery import DESCRIPTOR, READY
    from diff_radio_rx import notification
    from diff_sniff import FIRST

    pair = tws_setup(elf, app)
    pair.call("tws_afh_build", 0x1E28ACE, FIRST, OUTPUT, 0, result=True)
    pair.call("tws_afh_sent", 0x1E28AD2, FIRST)
    pair.call("tws_afh_exchange", 0x1E28AD4, FIRST, DATA, 10, OUTPUT, result=True)
    pair.call("tws_afh_receive", 0x1E28AD8, FIRST, DATA, 10)
    for esco in (0, 3):
        for cpu in pair.both:
            cpu.write(CONTROLLER+3155, "B", 1)
            cpu.store(DATA, bytes(range(48)))
            cpu.write(FIRST+77, "B", esco)
        pair.call("tws_lmp_exchange", 0x1E289E0, FIRST, DATA, 48, 0, result=True)
        length = pair.call("tws_lmp_build", 0x1E2895E, FIRST, OUTPUT, 1, result=True)
        expected = bytearray(range(48))
        expected[37] = esco or 37
        require(length == 48 and pair.factory.load(OUTPUT, length) == expected, "LMP snapshot")
        pair.call("tws_lmp_sent", 0x1E289CE, FIRST)
        require(not pair.call("tws_lmp_build", 0x1E2895E, FIRST, OUTPUT, 1, result=True),
                "Snapshot consumed")
    for initiator, interval, delay in ((1, 7, 24), (0, 1, 2), (0, 11, 10)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+3138, "BB", initiator, 0x13)
            cpu.write(CONTROLLER+3147, "B", 2)
            cpu.write(CONTROLLER+3156, "B", interval)
            cpu.write(CONTROLLER+3248, "I", READY)
            cpu.write(DATA, "I", interval)
        enqueue(pair, 2, b"first", queue=PENDING)
        enqueue(pair, 1, b"more", queue=PENDING)
        for _ in range(2):
            if initiator:
                length = pair.call("tws_lmp_build", 0x1E2895E, FIRST, OUTPUT, 1, result=True)
                require(length == 4 and pair.factory.read(OUTPUT, "I") == (delay,), "Local delay")
            else:
                pair.call("tws_lmp_exchange", 0x1E289E0, FIRST, DATA, 4, 0, result=True)
        require(pair.factory.read(CLOCK_STATE+96, "B") == (1,), "One timeout")
        require(pair.factory.regs[SLOTS+4] == delay, "Timeout in slots")
        fire(pair, delay, 1)
        require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Pending packets freed")
        require(pair.factory.read(CONTROLLER+3244, "I") == (0,), "Timer cleared")
        if initiator:
            require(pair.factory.read(READY+56, "I") == (1,), "Wake initiating task")
        else:
            notification(pair, 13)
            require(pair.factory.read(DESCRIPTOR+12, "I") == (0x13,), "Detach reason")
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0
    return pair.results()
