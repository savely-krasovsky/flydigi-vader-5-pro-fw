"""BR23 LE exchange RAM, indirect anchor registers and event masks."""

import random

from addresses import at, field, size
from baseband import FRAME, LINK as CLASSIC, USER, moved_pool_headers, radio_value, registers, transmit_bits
from board import controller
from controller_start import bind_controller_entry, bind_workers, check_transport, install_transport
from kernel import LOCK_DEPTH
from machine import IRQ_CONTROL, VECTORS, require
from memory import POOL_WINDOWS, Stacks
from p33 import READ
from test_diff_ccm import Accelerator, BlockPort, PORT as CCM_PORT
from test_diff_kernel import KernelPair
from test_diff_memory import MemoryPair
from timers import bind_timers

EXCHANGE = at("le_controller")
SLOTS = at("le_controller", "exchange.slots")
RADIOS = at("le_controller", "exchange.radios")
PAYLOAD = 0x12000
PORT = 0x1C801C
PHASE = 0x1CFC6C - PORT
WAKE = PHASE + 4
POWER = at("power")
LAYER = at("le_layer")
ACCEPT_COUNT = at("le_accept_count")
LE_ENABLE = 0x1CFC80 - PORT
LE_BASE = 0x1CFC84 - PORT
LE_END = 0x1CFCBC - PORT
LE_REGISTERS = (-28, -20, -16, -12, -8, -4, *range(0, 56, 4),
                PHASE, WAKE, LE_ENABLE, LE_BASE, LE_END)
# The pages of the stacks and the heap, below and above the page table.
PAGES = (0x28000, 0x3F00), (0x2CC00, 0x3380)


def variables(*names):
    """Windows of whole variables."""
    return tuple((at(name), size(name)) for name in names)


def le_radio(path, index=0):
    """A field of one of the two radio descriptors."""
    return at("le_controller", f"exchange.radios[{index}].{path}")


def le_slot(path, index=0):
    """A field of one of the two hardware slots."""
    return at("le_controller", f"exchange.slots[{index}].{path}")


# The second radio descriptor and the second hardware slot.
SECOND_RADIO = at("le_controller", "exchange.radios[1]")
SECOND_SLOT = at("le_controller", "exchange.slots[1]")
EVENTS = at("le_event_memory")
HEAP = (*variables("heap_end", "heap_minimum", "heap_available", "free_list"), *PAGES)


class LePort(Stacks):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys(LE_REGISTERS, 0))
        self.regs.update(dict.fromkeys(range(IRQ_CONTROL, IRQ_CONTROL+32, 4), 0))
        self.anchors = {}
        self.reads = {}
        self.accesses = []
        self.busy = 0
        self.p33.regs[0x35] = 0

    def p33_access(self, op, address, value):
        if address != 0x35 or op != READ:
            return super().p33_access(op, address, value)

    def mmio(self, address, width, write, value):
        if write and IRQ_CONTROL <= address < IRQ_CONTROL + 32:
            for slot in range(8):
                flags = value >> (4 * slot)
                self.cpu.irq_config(2 * (address - IRQ_CONTROL) + slot, flags & 1, flags >> 1 & 7)
        reg = address - PORT
        if reg not in LE_REGISTERS:
            return super().mmio(address, width, write, value)
        require(reg in self.regs and width == 4, f"LE access {address:#x}")
        if write:
            self.regs[reg] = value
            if reg == 0:
                key = (value >> 4 & 63, value >> 10)
                if value & 15 == 5:
                    self.anchors[key] = self.regs[4]
                else:
                    require(value & 15 == 2, "LE command")
                    self.regs[8] = self.anchors[key]
        else:
            value = self.reads[reg].pop(0) if self.reads.get(reg) else self.regs[reg]
            if reg == 28 and self.busy:
                self.busy -= 1
                value |= 2
        self.accesses.append((reg, write, radio_value(self, address, value)))
        return value


class DmaPair(KernelPair):
    def __init__(self, elf, app, windows, *args):
        self.exchange = (EXCHANGE, size("LeExchange"))
        self.check_exchange = self.exchange in windows
        super().__init__(elf, app, tuple(w for w in windows if w != self.exchange), *args)

    def check(self, name):
        super().check(name)
        if self.check_exchange:
            self.compare_pool(name, *self.exchange, translate=moved_pool_headers)


class DmaMemoryPair(DmaPair, MemoryPair):
    pass


class LePair(DmaPair):
    def check(self, name):
        super().check(name)
        a, b = self.both
        if a.accesses != b.accesses:
            index = next((i for i, (x, y) in enumerate(zip(a.accesses, b.accesses)) if x != y),
                         min(len(a.accesses), len(b.accesses)))
            raise AssertionError(f"{name} LE port access {index}: "
                                 f"{a.accesses[index:index+3]} != {b.accesses[index:index+3]}")
        require(a.p33.accesses == b.p33.accesses, f"{name} power timer")
        require(a.reads == b.reads, f"{name} scripted reads")
        require(a.anchors == b.anchors, f"{name} anchor registers")
        require(a.regs == registers(b) and a.writes == b.writes, f"{name} controller registers")
        for machine in self.both:
            machine.accesses.clear()


def expect_le_assert(pair, name, *args):
    """Observe the real assertion handler, including its permanent interrupt lock."""
    for cpu in pair.both:
        def asserting(*_, cpu=cpu):
            cpu.terminated = True

        cpu.observe_call("cpu_assert_debug", asserting)
        cpu.cpu.set_reg("icfg", 0x300)
    pair.call(name, *args, budget=50000)
    for cpu in pair.both:
        require(cpu.terminated and cpu.read(LOCK_DEPTH, "I") == (1,) and
                cpu.cpu.get_reg("icfg") == 0x100, f"Expected assertion lock in {name}")


def test_radio(elf, app):
    payload = at("le_controller", "exchange.transmit_pool")
    pair = LePair(elf, app, ((EXCHANGE, 1272), (payload, 512)), LePort)
    rng = random.Random(0x1E18530)
    for i in range(2):
        slot = pair.call("le_slot_alloc", result=True)
        radio = pair.call("le_radio_alloc", result=True)
        require(slot == at("le_controller", f"exchange.slots[{i}]") and
                radio == at("le_controller", f"exchange.radios[{i}]"), "LE exchange layout")
        for cpu in pair.both:
            cpu.write(slot, "I", radio)
        pair.call("le_attach", i, radio)
        pair.call("le_set_callbacks", radio, payload, payload+128)
        require(pair.factory.read(at("le_controller", f"exchange.instances[{i}]"), "H") ==
                (0x8000 | (radio-EXCHANGE),), "Instance")
        for index in range(17):
            value = rng.getrandbits(32)
            pair.call("le_anchor_write", slot, index, value)
            read = pair.call("le_anchor_read", slot, index, result=True)
            require(read == value, "Indirect anchor data")
        pair.call("le_anchor_stop", slot)
        require(pair.factory.anchors[i, 14] == 0, "Stop clears the high anchor word")
        pair.call("le_enable_interrupts", slot)
        for reg in (12, 16, 48):
            mask = 0x101 << i
            require(pair.factory.regs[reg] & mask == mask, "LE slot interrupt sources")
        pair.call("le_latency_disable", slot)
        for start in (0, 1, 2, 65536, 65537, 0xFFFFFF, 0xFFFFFFFF):
            pair.call("le_enable", slot, start)
            now = pair.call("le_clock", slot, result=True)
            require(now == (max(0, start-1) & 0xFFFFFF), "LE start clock")
        for name in ("le_suspend", "le_resume", "le_standby", "le_disable"):
            for _ in range(2):
                for cpu in pair.both:
                    cpu.busy = 3
                pair.call(name, slot)
        for held in range(0, 256, 32):
            for priority in (1, 31, 0, 7, 2, 32, 127, 255):
                for cpu in pair.both:
                    cpu.write(le_radio("priority", i), "B", held | 9)
                    cpu.write(le_radio("frame.priority_status", i), "HH", 3, 4)
                pair.call("le_set_priority", radio, priority)
                level = priority & 31 if priority else 9
                require(pair.factory.read(le_radio("priority", i), "B") == (held | level,),
                        "LE priority level")
                fields = (3, 4) if held & 32 else (priority, priority)
                require(pair.factory.read(le_radio("frame.priority_status", i), "HH") == fields,
                        "LE frame priority hold")
                pair.call("le_hold", radio, priority)
        for index in (0, 1, 2, 255):
            bank = int(index != 0)
            for length in (0, 1, 2, 27, 251, 255):
                for header in (*range(0, 1024, 47), 0xFFFF):
                    control = rng.randbytes(12)
                    sequence, override = rng.randrange(2), rng.randrange(2)
                    for cpu in pair.both:
                        cpu.store(le_radio("frame.tx0_pointer", i), control)
                        cpu.write(le_slot("sequence", i), "B", sequence)
                        cpu.write(le_slot("override_sequence", i), "B", override)
                        cpu.write(payload + field("LePacket.header"), "HB", header, length)
                    pair.call("le_prepare_tx", slot, payload, index)
                    other = 2 * (1 - bank)
                    for pointers in (0, 4, 8):
                        offset = pointers + other
                        require(pair.factory.load(le_radio("frame.tx0_pointer", i) + offset, 2) ==
                                control[offset:offset+2],
                                "Inactive transmit bank")
                    address = control[2*bank:2*bank+2]
                    if length:
                        address = (payload + field("LePacket.payload")-EXCHANGE).to_bytes(2,
                                                                                          "little")
                    require(pair.factory.load(le_radio("frame.tx0_pointer", i) + 2*bank, 2) ==
                            address, "Transmit DMA offset")
    for address in (0, RADIOS, SECOND_RADIO):
        pair.call("le_radio_free", address)
    for _ in range(128):
        values = [rng.getrandbits(32) for _ in range(4)]
        for cpu in pair.both:
            cpu.regs.update(zip((12, 20, 48, 52), values))
        pending = pair.call("le_event_pending", result=True)
        a, b, c, d = values
        require(pending == bool((a & b | c & d) & 255), "LE events")
    return pair.results()


DMA = ((EXCHANGE, size("LeExchange")), (controller("le_rx"), 4), (controller("le_tx"), 4))
ACTIVE_SLOTS = at("le_controller", "active_slots")
RX_POOL = at("le_controller", "exchange.receive_pool")
TX_POOL = at("le_controller", "exchange.transmit_pool")


def start_dma(pair):
    # Isolated queue tests have no radio port. The slot tests execute the
    # complete radio startup, including the pool and vector setup.
    for device in pair.both:
        device.store(EXCHANGE, bytes(16))
    for pointer, pool, length in ((controller("le_rx"), RX_POOL, size("LeExchange.receive_pool")),
                                  (controller("le_tx"), TX_POOL, size("LeExchange.transmit_pool"))):
        ptr = pair.call("packet_pool_init", pool, length, result=True)
        require(ptr == pool, "LE DMA pool")
        for device in pair.both:
            device.write(pointer, "I", ptr)
    pair.check("LE pool setup")


def check_dma_selection(pair):
    """An absent pool is fatal only if it is the requested direction."""
    class MissingPool(Exception):
        pass

    def asserted(*args):
        raise MissingPool

    for cpu in pair.both:
        cpu.hook("cpu_assert_debug", asserted)
    for transmit, pool in enumerate((RX_POOL, TX_POOL)):
        pointer = controller("le_tx" if transmit else "le_rx")
        for cpu in pair.both:
            cpu.write(pointer, "I", 0)
        other = pair.call("le_dma_alloc", 1 - transmit, 32, result=True)
        require(other and (other >= TX_POOL) != transmit, "DMA pool selection")
        pair.call("le_dma_release", other)
        for cpu in pair.both:
            try:
                cpu.call("le_dma_alloc", transmit, 32)
            except MissingPool:
                continue
            raise AssertionError("Missing DMA pool assertion")
        pair.check("LE missing DMA pool")
        for cpu in pair.both:
            cpu.write(pointer, "I", pool)


def test_queue(elf, app):
    queue, flag = 0x18000, 0x18010
    pair = DmaPair(elf, app, (*DMA, (queue, 20)))
    content = random.Random(0x1E1A710).randbytes(size("LeExchange"))
    for machine in pair.both:
        machine.store(EXCHANGE, content)
        machine.write(queue, "II", queue, queue)
    start_dma(pair)
    for transmit in (0, 1):
        for length in (1, 37, 259, 271):
            allocated = []
            while True:
                packet = pair.call("le_dma_alloc", transmit, length+8, result=True)
                if not packet:
                    break
                require((packet >= TX_POOL) == transmit, "DMA direction")
                allocated.append(packet)
                pair.call("le_queue_push", queue, packet)
            require(allocated, "Empty DMA pool")
            for expected in allocated[:len(allocated)//2]:
                first = pair.call("le_queue_pop", queue, result=True)
                require(first == expected, "DMA FIFO")
                pair.call("le_dma_release", first)
            pair.call("le_queue_clear", queue, budget=100000)
            pair.call("le_set_flag", flag, length)
            require(pair.call("le_queue_pop", queue, result=True) == 0, "Clear DMA")
    # The queue links are inside the DMA buffers. Release out of allocation
    # order to leave holes on both sides before coalescing the pool again.
    for transmit in (0, 1):
        packets = [pair.call("le_dma_alloc", transmit, 64, result=True)
                   for _ in range(5)]
        require(all(packets), "DMA fragment allocation")
        for index in (1, 3, 0, 4, 2):
            pair.call("le_queue_push", queue, packets[index])
        pair.call("le_queue_clear", queue)
        pair.call("le_queue_clear", queue)
        whole = pair.call("le_dma_alloc", transmit, 512, result=True)
        require(whole == packets[0], "Coalesced DMA storage")
        pair.call("le_dma_release", whole)
    check_dma_selection(pair)
    return pair.results()


PROBE, SENT = 0x1DFE010, 0x1DFE012
CALLBACKS = PAYLOAD+256


def prepare_tx(pair):
    start_dma(pair)
    for cpu in pair.both:
        cpu.write(SLOTS, "I", RADIOS)
        cpu.write(le_radio("tx_limit"), "H", 251)
        cpu.write(le_radio("context"), "II", 123, CALLBACKS)
        cpu.write(CALLBACKS, "III", 0, PROBE, 0)
        for head in (le_radio("control"), le_radio("data")):
            cpu.write(head, "II", head, head)
        cpu.hook(PROBE, lambda context, packet, *_,
                 m=cpu: m.events.append(("probe", context, m.origin(packet))))
        cpu.hook(SENT, lambda context, *_, m=cpu: m.events.append(("sent", context)))
        cpu.store(PAYLOAD, bytes(range(256)))


def compare_tx_failure(elf, app):
    # The original controller writes the header of a packet even when
    # its TX pool has no space. Keep this path in an isolated RAM image.
    class TxAssertion(Exception):
        pass

    def asserted(*args):
        raise TxAssertion

    pair = LePair(elf, app, (*DMA, (0, 16)), LePort)
    prepare_tx(pair)
    for cpu in pair.both:
        cpu.hook("cpu_assert_debug", asserted)
    for _ in range(20):
        if not pair.call("le_tx_alloc", 251, result=True):
            break
    else:
        raise AssertionError("Expected to exhaust the TX pool")

    for name, callback in (("le_send_control", SENT), ("le_send_data", 0)):
        for length in (252, 27):
            args = (SLOTS, callback, 2, PAYLOAD, length) if callback else (SLOTS, 2, PAYLOAD,
                                                                           length)
            for cpu in pair.both:
                cpu.store(0, bytes([0xA5])*16)
                try:
                    cpu.call(cpu.symbols[name], *args)
                except TxAssertion:
                    continue
                raise AssertionError(f"Missing {name} assertion")
            pair.check("LE TX failure")
            expected = bytearray([0xA5])*16
            if length <= 251:
                sent, header = field("LePacket.sent"), field("LePacket.header")
                expected[sent:sent+4] = callback.to_bytes(4, "little")
                expected[header:header+3] = bytes((0xA0, 0xA5, length))
            require(pair.factory.load(0, 16) == expected, "TX failure header in low RAM")
    return pair.results()


def compare_tx_transitions(elf, app):
    # Route an isolated frame through the I/O model so the radio can
    # change all three status bits between the two sets of reads.
    STATUS = toggle, first_done, second_done = tuple(field(f"LeRadio.frame.{name}") for name in (
        "tx_toggle", "tx0_control", "tx1_control"))

    class SwitchingRadio(LePort):
        def mmio(self, address, width, write, value):
            offset = address - PORT
            if offset == field("LeRadio.state"):
                return 6
            if offset == field("LeRadio.tx_lock"):
                if write:
                    self.events.append(("lock", value))
                return 0
            if offset in STATUS:
                expected, length, status = self.reads.pop(0)
                require((expected, length) == (offset, width) and not write, "TX snapshot order")
                return status
            return super().mmio(address, width, write, value)

    pair = KernelPair(elf, app, ((SLOTS, size("LeSlot")),), SwitchingRadio)
    for cpu in pair.both:
        cpu.write(SLOTS, "I", PORT)
        cpu.hook("le_tx_refresh",
                 lambda slot, bank, empty, _, m=cpu: m.events.append((m.origin(slot), bank, empty)))

    for before in range(8):
        for after in range(8):
            for cpu in pair.both:
                cpu.reads = []
                for bits in (before, after):
                    cpu.reads.extend(((toggle, 2, 0xFFFE | (bits & 1)),
                                      (first_done, 1, 0xFE | (bits >> 1 & 1)),
                                      (second_done, 1, 0xFE | (bits >> 2))))
            pair.call("le_tx_service", SLOTS)
            chosen = after if (before ^ after) in (1, 3, 7) else before
            first = chosen & 1
            refresh = [(SLOTS, bank, chosen >> (bank + 1) & 1) for bank in (first, first ^ 1)]
            for cpu in pair.both:
                require(not cpu.reads and cpu.events == [("lock", 1), *refresh, ("lock", 0)],
                        f"TX transition {before} to {after}")
    return pair.results()


def test_tx(elf, app):
    pair = LePair(elf, app, (*DMA, (PAYLOAD, 272)), LePort)
    prepare_tx(pair)
    rng = random.Random(0x1E191A4)
    for cpu in pair.both:
        cpu.anchors[0, 2] = 0xFFFF

    def service():
        pair.call("le_tx_service", SLOTS)
        require(pair.factory.events == pair.rebuilt.events, "Radio completion order")

    for i in range(64):
        for cpu in pair.both:
            cpu.write(le_radio("state"), "B", (0, 2, 5, 8)[i % 4])
            cpu.write(le_radio("latency"), "B", i & 1)
        for n in (0, 1, 27, 251):
            pair.call("le_send_data", SLOTS, i % 4, PAYLOAD, n)
            pair.call("le_send_control", SLOTS, SENT, 3, PAYLOAD, n)
        for _ in range(5):
            state = rng.choice((6, 7))
            toggle, first, second, data, control, lock = (rng.randrange(2) for _ in range(6))
            for cpu in pair.both:
                cpu.write(le_radio("state"), "B", state)
                cpu.write(le_radio("frame.tx_toggle"), "H", toggle)
                cpu.write(le_radio("frame.tx0_control"), "BB", first, second)
                cpu.write(le_radio("tx_lock"), "I", lock)
                cpu.write(le_radio("block_data"), "BB", data, control)
            service()
        for _ in range(6):
            for cpu in pair.both:
                cpu.write(le_radio("frame.tx0_control"), "BB", 1, 1)
                cpu.write(le_radio("tx_lock"), "I", 0)
                cpu.write(le_radio("block_data"), "BB", 0, 0)
            service()
        require(pair.factory.read(le_radio("tx"), "2I") == (0, 0), "Busy transmitter")
    counts, coverage = pair.results()
    for case in (compare_tx_failure, compare_tx_transitions):
        added, visited = case(elf, app)
        counts.update(added)
        coverage.update(visited)
    return counts, coverage


class RadioDma(Accelerator):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update({52: 0x11223344, 56: 0, 60: 0, 64: 0})

    def mmio(self, address, width, write, value):
        response = super().mmio(address, width, write, value)
        if write and address == CCM_PORT and value & 0x50000 and not value & (1 << 30):
            source, destination, length = (self.regs[k] for k in (36, 40, 44))
            self.events.append(("dma", self.origin(source), self.load(source, length)))
            self.store(destination, bytes(range(255, 255-length, -1)))
        return response

    def check_dma(self, other):
        require(self.events == other.events, "CCM input and callbacks")
        accesses = [(reg, write, other.origin(value) if reg in (36, 40) else value)
                    for reg, write, value in other.io]
        require(self.io == accesses, "CCM transfer parameters and DMA addresses")


def test_tx_dma(elf, app):
    pair = DmaPair(elf, app, (*DMA, (PAYLOAD, 272)), RadioDma)
    prepare_tx(pair)
    for machine in pair.both:
        machine.write(le_radio("tx_enabled"), "BB", 1, 7)
        machine.write(le_radio("tx_counter"), "I", 0x12345678)
        machine.store(le_radio("iv"), bytes(range(24)))
    for state in (6, 7):
        for llid in (1, 2):
            for length in (0, 1, 27, 251):
                for cpu in pair.both:
                    cpu.write(le_radio("state"), "B", state)
                    cpu.write(le_radio("frame.tx0_control"), "BB", 1, 1)
                    cpu.io.clear()
                pair.call("le_send_data", SLOTS, llid, PAYLOAD, length)
                packet, = pair.factory.read(le_radio("tx"), "I")
                require(packet and pair.factory.read(packet + field("LePacket.length"), "B") ==
                        (length+4,), "LE MIC size")
                require(pair.factory.load(packet + field("LePacket.payload") + length, 4) ==
                        bytes.fromhex("11223344"),
                        "LE result placement")
                pair.factory.check_dma(pair.rebuilt)
    return pair.results()


LINK = 0x18800
ACL = PAYLOAD + 512


def register_link(machine, handle=0x50):
    links = at("le_layer", "links")
    entry, outstanding = LINK + field("LeLink.entry"), LINK + field("LeLink.outstanding")
    machine.write(at("le_layer", "count"), "B", 1)
    machine.write(links, "II", entry, entry)
    machine.write(LINK, "I", SLOTS)
    machine.write(entry, "II", links, links)
    machine.write(LINK + field("LeLink.handle"), "H", handle)
    machine.write(outstanding, "II", outstanding, outstanding)


def test_link(elf, app):
    outstanding = LINK + field("LeLink.outstanding")
    windows = (*DMA, *variables("le_layer"), (LINK, size("LeLink")), (ACL, 512), *HEAP)
    pair = DmaMemoryPair(elf, app, windows, Stacks)
    for machine in pair.both:
        machine.start_stacks()
    prepare_tx(pair)
    pair.call("le_find", 0x50, result=True)
    for cpu in pair.both:
        register_link(cpu)
        cpu.store(ACL+4, bytes(range(256))*2)
    for instant in (0, 1, 0x100, 0x7FFE, 0xFFFF):
        for distance in (-4, -1, 0, 1, 2, 0x7FFE, 0x7FFF, 0x8000, 0xFFFF):
            pair.call("le_instant_passed", instant,
                      (instant - distance) & 0xFFFF, result=True)
    for handle in (0, 0x50, 0x51, 0xFFF):
        pair.call("le_find", handle, result=True)
        if handle != 0x50:
            pair.call("le_send_acl", handle, ACL, 27)
    for flag in range(16):
        for limit in (27, 64, 251):
            for length in (0, 1, limit-1, limit, limit+1, 297):
                for cpu in pair.both:
                    cpu.write(ACL, "HH", flag << 12 | 0x50, length)
                    cpu.write(LINK + field("LeLink.length.tx"), "H", limit)
                pair.call("le_push_acl", ACL, budget=50000)
                pending, = pair.factory.read(outstanding, "I")
                count = max(1, (length+limit-1)//limit)
                require(pair.factory.read(pending+8, "B") == (count,), "LE fragment accounting")
                require(pair.rebuilt.load(pending, 12) == pair.factory.load(pending, 12),
                        "Outstanding ACL descriptor")
                for i in range(count):
                    p = pair.call("le_queue_pop", le_radio("data"), result=True)
                    part = min(length-i*limit, limit)
                    head = 1 if i or flag & 1 else 2
                    require(pair.factory.read(p + field("LePacket.header"), "HB") ==
                            (head << 4, part), "LE fragment")
                    require(pair.factory.load(p + field("LePacket.payload"), part) ==
                            pair.factory.load(ACL+4+i*limit, part), "LE payload")
                    pair.call("le_dma_release", p)
                for cpu in pair.both:
                    cpu.write(outstanding, "II", outstanding, outstanding)
                pair.call("free", pending)
    return pair.results()


def test_receive(elf, app):
    from test_diff_hci import TransportPair, launch_hci_task
    from test_diff_tasks import boot

    pair = boot(elf, app, pair_type=TransportPair)
    pair.windows += (*DMA, (LINK, size("LeLink")), (PAYLOAD, 128), *variables("le_layer"),
                     (pair.pointer, 4))
    start_dma(pair)
    launch_hci_task(pair)
    pair.attach()
    for cpu in pair.both:
        register_link(cpu, 0x345)
    for llid in range(4):
        for length in (0, 1, 27, 251):
            packet = pair.call("le_dma_alloc", 0, field("LeReceive.payload")+length, result=True)
            header = packet + field("LeReceive.acl_header")
            for cpu in pair.both:
                cpu.write(packet + field("LeReceive.header"), "HB", llid << 4 | 0x30F, length)
                cpu.store(header, b"abcd"+bytes(range(length)))
            pair.call("le_receive_data", LINK, packet)
            handle = 0x345 | llid << 12
            if llid not in (1, 2):
                # The dispatcher skips these packets. The lower-level
                # delivery function keeps the second header byte intact.
                require(pair.factory.load(header, 4) == b"abcd", "Invalid ACL type forwarded")
                pair.call("le_deliver_acl", LINK, packet)
                handle = ord("b") << 8 | 0x45
            if length:
                pair.call("task_wait", PAYLOAD, result=True)
                require(pair.factory.read(PAYLOAD, "III") ==
                        (0x400002, header, length+4), "Received ACL message")
                require(pair.factory.read(header, "HH") ==
                        (handle, length), "Received ACL header")
            else:
                require(pair.factory.load(header, 4) == b"abcd", "Empty ACL header written")
            pair.call("le_release_acl", header)

    # Isolate the Central LLID switch from the delivery function. Even a
    # valid termination PDU must not reach the Peripheral control handler.
    for cpu in pair.both:
        cpu.hook("le_deliver_acl",
                 lambda link, packet, *_, m=cpu: m.events.append(("acl", link, packet)))
        cpu.hook("le_packet",
                 lambda link, packet, *_, m=cpu: m.events.append(("peripheral", link, packet)))
        cpu.store(PAYLOAD + field("LeReceive.payload"), b"\x02\x13")
    for flags in (0, 0xFFCF):
        for llid in range(4):
            for cpu in pair.both:
                cpu.write(PAYLOAD + field("LeReceive.header"), "HB", flags | llid << 4, 2)
            pair.call("le_receive_data", LINK, PAYLOAD)
            expected = [("acl", LINK, PAYLOAD)] if llid in (1, 2) else []
            require(pair.factory.events == pair.rebuilt.events == expected,
                    f"Central receive LLID {llid} with flags {flags:#x}")
    return pair.results()


def test_routing(elf, app):
    windows = (*DMA, *variables("le_layer"), (LINK, size("LeLink")), (CLASSIC, 1024),
               *variables("acl_tx_pool", "acl_rx_pool", "connections", "pending_page_scan",
                          "pending_inquiry_scan", "acl_rx_quotas", "acl_tx_ready"), *HEAP)
    pair = DmaMemoryPair(elf, app, windows, Stacks)
    for machine in pair.both:
        machine.start_stacks()
    prepare_tx(pair)
    pair.call("bulk_start")
    for cpu in pair.both:
        register_link(cpu)
        cpu.write(LINK + field("LeLink.length.tx"), "H", 27)
        cpu.write(at("connections", "[0].handle"), "H", 0x50)
        cpu.write(at("connections", "[0].link"), "I", CLASSIC)
        cpu.write(CLASSIC + field("RadioLink.frame"), "I", FRAME)
        cpu.write(USER, "II", USER, USER)
        cpu.write(ACL, "HH4s", 0x2050, 4, b"Test")
    pair.call("controller_receive", 2, ACL, 8)
    require(pair.factory.read(USER, "I") == (USER,), "LE takes precedence")
    pair.call("controller_route_acl", ACL, 8)
    require(pair.factory.read(USER, "I") != (USER,), "Shared handle route")
    for cpu in pair.both:
        cpu.write(at("le_layer", "count"), "B", 0)
    pair.call("controller_receive", 2, ACL, 8)
    for cpu in pair.both:
        cpu.write(at("connections", "[0].handle"), "H", 0)
    pair.call("controller_receive", 2, ACL, 8)
    return pair.results()


def test_events(elf, app):
    from test_diff_hci import start_controller

    pair = start_controller(elf, app)
    layer, events = at("le_layer"), at("le_event_memory")
    link, packet, fields, message = 0x18200, 0x18400, 0x18500, 0x18580
    host, pool = 0x18600, 0x18700
    pair.windows += (*variables("hci_info", "le_info", "le_layer", "le_request_rejected",
                                "le_accept_count"), (link, 0x800))
    pair.call("packet_pool_init", events, 512, result=True)
    pair.call("lbuf_init", pool, 512, 4, 0, result=True)
    for cpu in pair.both:
        cpu.write(layer, "II", events, events)
        cpu.write(at("le_layer", "worker.group"), "I", at("controller_workers"))
        cpu.write(controller("host"), "I", host)
        cpu.write(host, "III", pool, pool, 1)
        cpu.write(link + field("LeLink.handle"), "H", 0x245)
        cpu.write(link + field("LeLink.parameters.interval"), "HHH", 36, 2, 300)
        cpu.store(packet + field("LeReceive.payload"), bytes(range(16)))
        cpu.store(fields, b"1Hc08\0")
        cpu.write(ACCEPT_COUNT, "B", 25)
    pair.call("le_accept_init")

    def notified():
        require(pair.factory.read(at("le_layer", "worker.ready"), "BB") == (1, 0),
                "LE worker readiness")
        pair.call("task_wait", message, result=True)
        require(pair.factory.read(message, "I") == (255,), "LE controller wake")
        for cpu in pair.both:
            cpu.write(at("le_layer", "worker.ready"), "BB", 0, 2)

    def meta(payload):
        notified()
        event = pair.call("packet_pop", events, result=True)
        require(event and pair.factory.load(event, len(payload)+2) ==
                bytes([62, len(payload)])+payload,
                "LE meta event")
        pair.call("packet_release", event)

    def h4(payload):
        event = pair.call("lbuf_pop", pool, 1, result=True)
        if payload:
            require(event and pair.factory.load(event+1, len(payload)) == payload, "HCI event")
            pair.call("lbuf_free", event)
        else:
            require(not event, "Suppressed event")

    for enabled in (False, True):
        for subevent in range(1, 65):
            mask = (1 << (subevent-1)).to_bytes(8, "little")
            for cpu in pair.both:
                cpu.write(at("hci_info", "event_mask[7]"), "B", 0x20 if enabled else 0xDF)
                cpu.store(at("le_info"), mask)
            for number in (subevent % 64+1, subevent):
                sent = pair.call("le_meta_event", number, fields,
                                 0x22, 0x245, packet+26, result=True)
                require(sent == (enabled and number == subevent), "LE event mask")
                if sent:
                    meta(bytes([number, 0x22, 0x45, 2])+bytes(range(1, 9)))
    for cpu in pair.both:
        cpu.store(at("le_info"), bytes([255])*8)
        # The failure event must not report an address left on the stack.
        cpu.store(cpu.call_stack-64, b"\xA5"*64)
    pair.call("le_connection_complete", 0, 2)
    meta(b"\x01\x02"+bytes(17))
    for cpu in pair.both:
        cpu.write(link + field("LeLink.peer.kind"), "B6s", 1, b"123456")
        cpu.write(link + field("LeLink.role"), "BB", 1, 4)
    pair.call("le_connection_complete", link, 0)
    meta(bytes.fromhex("01 00 4502 01 01")+b"123456"+bytes.fromhex("2400 0200 2c01 04"))
    pair.call("le_update_success", link)
    meta(bytes.fromhex("03 00 4502 2400 0200 2c01"))
    for result, status in enumerate((0, 1, 2, 0x1A, 0x22)):
        if result < 4:
            pair.call("le_update_complete", link, packet, result)
            meta(bytes([3, status])+bytes.fromhex("4502 2400 0200 2c01"))
        if result in (0, 3):
            pair.call("le_features_complete", link, packet, result)
            meta(bytes([4, status, 0x45, 2])+bytes(range(1, 9)))
        pair.call("le_refresh_complete", link, packet, result)
        h4(bytes([48, 3, status, 0x45, 2]))
        for encrypted, secure in ((0, 0), (2, 0), (1, 1)):
            for cpu in pair.both:
                cpu.write(link + field("LeLink.encrypted"), "B", encrypted)
                cpu.write(at("hci_info", "secure_connections"), "B", secure)
            pair.call("le_encryption_change", link, packet, result)
            h4(None if secure else bytes([8, 4, status, 0x45, 2, int(bool(encrypted))]))
    for cpu in pair.both:
        cpu.write(link + field("LeLink.state"), "B", 6)
    pair.call("le_connection_failed", link)
    notified()
    h4(bytes.fromhex("05 04 00 4500 3e"))
    pair.call("le_disconnected", link, 0x13)
    h4(None)

    class UnexpectedResult(Exception):
        pass

    def asserted(*_):
        raise UnexpectedResult

    for cpu in pair.both:
        cpu.write(at("hci_info", "secure_connections"), "B", 0)
        cpu.hook("cpu_assert_debug", asserted)
    # Rejections require a packet. Only selected procedures can time out.
    for name, result in (("le_update_complete", 4), ("le_features_complete", 2),
                         ("le_encryption_change", 1), ("le_refresh_complete", 2)):
        for cpu in pair.both:
            try:
                cpu.call(cpu.symbols[name], link, 0, result)
            except UnexpectedResult:
                continue
            raise AssertionError(f"Missing {name} assertion")
        pair.check(f"{name} assertion")
    return pair.results()


LE_SETTINGS = variables("le_suggested_tx_octets", "le_suggested_tx_time", "le_initial_tx_octets",
                        "le_initial_tx_time", "le_info", "le_accept_count")


def test_config(elf, app):
    count = ACCEPT_COUNT
    pair = MemoryPair(elf, app, (*LE_SETTINGS, *variables("bt_address_text", "le_layer"),
                                 (LINK, size("LeLink")), (PAYLOAD, 40), *HEAP), Stacks)
    for cpu in pair.both:
        cpu.start_stacks()
        register_link(cpu)
        cpu.store(LINK + field("LeLink.parameters.channels"), b"abcde")
    for handle in (0, 0x50, 0xF050, 0x51):
        for cpu in pair.both:
            cpu.write(PAYLOAD, "HH", handle, 0x456)
            cpu.store(PAYLOAD+8, bytes(5))
        pair.call("le_write_default_length", PAYLOAD)
        status = pair.call("le_read_channels", PAYLOAD+8, PAYLOAD, result=True)
        require(status == (0 if handle & 4095 == 0x50 else 2), "Channel map handle")
        require(pair.factory.load(PAYLOAD+8, 5) == (bytes(5) if status else b"abcde"),
                "Channel map")

    pair.call("le_accept_init")

    def address(kind, number):
        for cpu in pair.both:
            cpu.write(PAYLOAD, "B6s5s", kind, number.to_bytes(6, "big"), b"abcde")

    def add(kind, number):
        address(kind, number)
        pair.call("le_accept_add", PAYLOAD, budget=20000)

    def remove(kind, number, expected):
        address(kind, number)
        status = pair.call("le_accept_remove", PAYLOAD, result=True, budget=20000)
        require(status == expected, f"Accept list removal {kind}/{number} returned {status}")

    remove(1, 1, 0x12)
    add(1, 1)
    remove(0, 1, 0x12)
    require(pair.factory.read(count, "B") == (0,), "Address removed despite type mismatch")
    for number in range(26):
        add(number % 2, number)
    require(pair.factory.read(count, "B") == (25,), "Accept list capacity")
    remove(1, 25, 0x12)
    for number in (8, 22, 0, 24):
        remove(number % 2, number, 0x12)
    add(0, 21)
    remove(1, 21, 0x12)
    require(pair.factory.read(count, "B") == (20,), "Mixed address types")
    pair.call("le_accept_init")
    remove(1, 1, 0x12)

    # Keep the released bytes intact to reach the successful second
    # comparison. The first matching address has the other address type.
    add(1, 42)
    add(0, 42)
    head = at("le_info", "accept_list")
    first, last = pair.factory.read(head, "II")
    require(first != last and head not in (first, last), "Two accept-list records")
    for cpu in pair.both:
        def hold_record(record, *_, machine=cpu):
            link = record + field("AcceptEntry.entry")
            require(machine.read(link, "II") == (link, link), "Released record still linked")
            machine.events.append((link, *(machine.origin(p) for p in machine.read(head, "II"))))

        cpu.hook("le_release", hold_record)
    remove(1, 42, 0)
    require(pair.factory.events == pair.rebuilt.events == [(first, last, last), (last, head, head)],
            "Accept-list successor and unlink order")
    require(pair.factory.read(count, "B") == (0,), "Accept-list count after both removals")

    # The normal allocator halts on failure. Force a NULL return here to
    # check the accept list's own guard before it copies the command.
    class AllocationFailed(Exception):
        pass

    def no_entry(length, *_):
        require(length == size("AcceptEntry"), "Accept list allocation size")
        return 0

    def asserted(*_):
        raise AllocationFailed

    before = pair.factory.read(count, "B")
    for cpu in pair.both:
        cpu.hook("le_allocate", no_entry)
        cpu.hook("cpu_assert_debug", asserted)
        try:
            cpu.call("le_accept_add", PAYLOAD)
        except AllocationFailed:
            require(cpu.read(count, "B") == before, "Failed allocation changed the accept list")
            continue
        raise AssertionError("Missing accept list allocation assertion")
    pair.check("LE accept list allocation failure")
    return pair.results()


def test_commands(elf, app):
    table, capture = 0x18300, 0x1DF8400
    pair = KernelPair(elf, app, (*LE_SETTINGS, *variables("le_layer"), (PAYLOAD, 64),
                                 (LINK, size("LeLink"))), BlockPort)
    for cpu in pair.both:
        register_link(cpu)
        cpu.store(LINK + field("LeLink.parameters.channels"), b"abcde")
        install_transport(cpu, table, capture)
        cpu.hook(capture, lambda kind, data, length, _, m=cpu:
                 m.events.append((kind, m.load(data, length))))
        cpu.write(at("le_info", "acl_packets"), "BxH", 8, 27)
        cpu.store(at("le_info", "features"), b"\x21"+bytes(7))
        cpu.samples = list(reversed(range(8)))
        for i in range(4):
            cpu.regs[12+i*4] = int.from_bytes(bytes(range(4*i, 4*i+4)), "little")

    def execute(command, data):
        for cpu in pair.both:
            cpu.store(PAYLOAD, data)
            cpu.io.clear()
        opcode = 0x2000+command
        result = pair.call("le_command", opcode, PAYLOAD, len(data), result=True)
        events = pair.factory.events
        require(events == pair.rebuilt.events, f"LE {opcode:#x} response")
        require(pair.factory.io == pair.rebuilt.io, f"LE {opcode:#x} register order")
        require(result == (0 < command <= 0x34 and command not in (4, 48, 49, 50)), "LE support")
        return events

    args = {1: b"\xff"*8, 5: b"ABCDEF", 0x15: b"\x50\xf0", 0x17: bytes(range(32)),
            0x24: bytes.fromhex("fb00 4808")}
    replies = {1: b"\0", 2: bytes.fromhex("00 1b00 08"), 3: b"\0\x21"+bytes(7), 5: b"\0",
               7: b"\0\x01", 11: b"\x0c", 12: b"\x0c", 14: b"\x0c", 15: b"\0\x19", 16: b"\0",
               0x15: b"\x00\x50\x00abcde", 0x17: b"\0"+bytes(range(16)),
               0x18: b"\0"+bytes(range(8)), 0x1C: bytes.fromhex("00 ffffff1f 00000000"),
               0x1E: b"\0", 0x23: bytes(5), 0x24: b"\0",
               0x2F: bytes.fromhex("00 fb00 4808 fb00 4808")}
    for command in range(0x37):
        if command in (6, 8, 9, 10, 17, 18, 0x16, 0x19, 0x1A, 0x1B, 0x22):
            continue  # Exercise the local LE queries and commands here.
        events = execute(command, args.get(command, b""))
        if command in replies:
            body = replies[command]
            expected = bytes([14, len(body)+3, 1, command, 0x20])+body
        elif command in (13, 0x25, 0x26):
            expected = bytes([15, 4, 12 if command == 13 else 0, 1, command, 0x20])
        else:
            require(not events, f"LE {command:#x} silent")
            continue
        require(events == [(4, expected)], f"LE reply {command:#x}")
    require(execute(0x23, b"") == [(4, bytes.fromhex("0e 08 01 23 20 00 fb00 4808"))],
            "Suggested length readback")
    return pair.results()


def test_timing(elf, app):
    rng = random.Random(0x1E19754)
    pair = LePair(elf, app, ((EXCHANGE, 1272), (PAYLOAD, 64), *variables("rf")), LePort)
    for i in range(2):
        slot = at("le_controller", f"exchange.slots[{i}]")
        radio = at("le_controller", f"exchange.radios[{i}]")
        initial = rng.randbytes(size("LeRadio"))
        for cpu in pair.both:
            cpu.write(slot, "I", radio)
            cpu.store(radio, initial)
        for channels in (0, (1 << 37)-1, (1 << 40)-1, *(1 << n for n in range(37)),
                         *(rng.getrandbits(40) for _ in range(64))):
            for cpu in pair.both:
                cpu.store(PAYLOAD, channels.to_bytes(5, "little"))
            pair.call("le_set_channels", radio, PAYLOAD)
            active = bytes(n for n in range(37) if channels & (1 << n))
            enabled = len(active)
            require(pair.factory.read(le_radio("frame.channel_map[2]", i), "H")[0] >> 5 == enabled,
                    "Channel table size")
            offsets = bytes((*range(2, 24, 2), *range(26, 78, 2), 0, 24, 78))
            require(pair.factory.load(le_radio("frame.frequency_index[0]", i), 40) ==
                    bytes(range(40)), "LE channel numbers")
            require(pair.factory.load(le_radio("frame.frequencies[0]", i), 40) == offsets,
                    "Data and advertising frequencies")
            require(pair.factory.load(le_radio("frame.frequency_index[1]", i), enabled) == active,
                    "Enabled channel order")
            require(pair.factory.load(le_radio("frame.frequencies[1]", i), enabled) ==
                    bytes(offsets[n] for n in active),
                    "Enabled channel frequencies")
            require(pair.factory.load(le_radio("frame.frequencies[1][37]", i), 3) == offsets[-3:],
                    "Advertising frequencies")
        for policy in (0, 1, 2, 3, 4, 255):
            for cpu in pair.both:
                cpu.write(le_radio("frame.filter", i), "H", 0xFFFF)
            pair.call("le_set_filter", radio, policy)
            expected = 0xE7 | (policy << 3 if policy < 4 else 0)
            require(pair.factory.read(le_radio("frame.filter", i), "H") == (expected,),
                    "Scan and connection filters")
        for kind in (0, 1, 2, 255):
            address = rng.randbytes(6)
            for cpu in pair.both:
                cpu.store(PAYLOAD+1, address)
            pair.call("le_peer_address", radio, kind, PAYLOAD+1)
            require(pair.factory.load(le_radio("peer.kind", i), 7) == bytes([bool(kind)]) + address,
                    "LE peer identity")
            require(pair.factory.load(le_radio("frame.target", i), 6) == address,
                    "LE address comparator")
        for mask in range(8):
            pair.call("le_set_adv_channels", slot, mask)
            selected = [37+n for n in range(3) if mask & (1 << n)]
            first = selected[0] if selected else 0
            step = selected[1] - first if len(selected) > 1 else 0
            flags = (0 if mask & 1 else 64) | (128 if mask & 4 else 0)
            require(pair.factory.anchors[i, 6] == 0x4000 | step << 8 | flags | first,
                    "Advertising channel order")
        for offset in (0, 1, 3, 0x7FFF, 0x8000, 0xFFFFFFFF):
            pair.call("le_set_offset", slot, offset)
            require(pair.factory.anchors[i, 4] == (0x8000 | offset if offset else 0),
                    "A zero slot offset disables the anchor")
        for usec in (-0x80000000, -626, -625, -624, 0, 624, 625, 0x7FFFFFFF):
            period = (abs(usec) // 625) * (-1 if usec < 0 else 1)
            for enable in (0, 1):
                pair.call("le_set_period", slot, usec & 0xFFFFFFFF, enable)
                require(pair.factory.anchors[i, 1] == period & 0xFFFF, "Whole 625 us slots")
                high = (period >> 16 | enable << 15) & 0xFFFFFFFF
                require(pair.factory.anchors[i, 15] == high, "Signed period high word")
        for duration in (0, 1, 624, 625, 626, 65535, 0x123456, 0xFFFFFFFF):
            pair.call("le_set_window", radio, 50, duration)
            pair.call("le_set_widening", radio, duration)
            pair.call("le_set_interval", slot, duration)
            require(pair.factory.read(le_radio("frame.event_count", i), "H") == (0,),
                    "Changing the interval resets events")
            pair.call("le_set_instant", slot, duration)
        for mode in range(8):
            pair.call("le_set_mode", slot, mode, mode & 1, mode * 27)
        for offset in (-32768, -200, -1, 0, 1, 200, 32767):
            for cpu in pair.both:
                cpu.write(at("rf", "oscillator_offset"), "h", offset)
            pair.call("le_update_compensation", slot)
        for bank in (0, 1, 2):
            pair.call("le_prepare_rx", radio, RX_POOL+48+bank*300, bank)
        pair.call("le_clear_timeout", slot)
        pair.call("le_adv_timeout", slot)
    return pair.results()


def list_entries(cpu, head):
    """Follow the two links that start each BR23 list entry."""
    head = cpu.at(head)
    previous, current = head, cpu.read(head, "I")[0]
    seen = set()
    while current != head:
        require(current and current not in seen, f"List cycle at {current:#x}")
        seen.add(current)
        following, back = cpu.read(current, "II")
        require(back == previous, f"List predecessor at {current:#x}")
        yield current
        previous, current = current, following
    require(cpu.read(head+4, "I") == (previous,), f"List tail at {head:#x}")


class RadioPair(LePair):
    timer_callbacks = {}
    tx_pool = None

    def __init__(self, *args):
        super().__init__(*args)
        # The windows cover the whole heap. Unlinking an entry right before its
        # release can leave its links as they were, so clear them in both.
        for cpu in self.both:
            def clear(block, *_, cpu=cpu):
                if block:
                    cpu.store(block, bytes(8))

            cpu.observe_call("free", clear)

    def bind_messages(self):
        # A one-shot timer can disappear before the controller runs.
        # Follow the queued copy of its callback through the ring.
        for mailbox in list_entries(self.factory, at("mailboxes")):
            queue = mailbox + field("Mailbox.queue")
            head, end, _, last = self.factory.read(queue, "4I")
            count, capacity, width = self.factory.read(queue + field("Queue.count"), "3I")
            require(width == 4 and end == head+4*capacity and count <= capacity,
                    "Controller mailbox bounds")
            cursor = last-head+4
            while count:
                header, = self.factory.read(head + cursor % (end-head), "I")
                size = (header & 255)+1
                require(size <= count, "Controller message length")
                if header >> 28 == 3 and size == 4:
                    pointer = head + (cursor+4) % (end-head)
                    callback, = self.factory.read(pointer, "I")
                    if callback in self.timer_callbacks:
                        self.bind_heap_pointer(pointer, self.timer_callbacks[callback])
                count -= size
                cursor += size*4

    def bind_heap_pointer(self, pointer, symbol):
        # The same object can occur in a connection window and the MMU
        # backing pages. Keep the binding for the bytes left after free.
        physical = self.factory.physical(pointer)
        require(self.rebuilt.physical(self.moved(int(pointer))) == self.moved(physical),
                "Radio allocation mapping")
        self.bind_pointer(physical, symbol)
        if physical != pointer:
            self.bind_pointer(pointer, symbol)

    def check(self, name):
        if name == "controller_launch":
            bind_controller_entry(self)
        if self.timer_callbacks:
            bind_timers(self, callbacks=self.timer_callbacks,
                        owners={at(name): name for name in ("controller_name", "core_name")})
        for client in list_entries(self.factory, POWER):
            # Clients use the same registry. The context selects
            # either the Classic baseband or an individual LE slot.
            context, = self.factory.read(client + field("PowerClient.context"), "I")
            if context == at("baseband", "power"):
                self.bind_heap_pointer(client + field("PowerClient.ops"), "classic_power_ops")
            elif context in (SLOTS, SECOND_SLOT):
                self.bind_heap_pointer(client + field("PowerClient.ops"), "le_power_ops")
        super().check(name)
        if self.tx_pool:
            self.compare_pool(name, *self.tx_pool, retained=transmit_bits)


def radio_pair(elf, app, model=LePort, *, pair_type=RadioPair):
    windows = (*DMA, *POOL_WINDOWS, *variables("power", "rf"), (ACTIVE_SLOTS, 4), *HEAP)
    pair = pair_type(elf, app, windows, model)
    check_transport(pair)
    bind_workers(pair)
    pair.bind_pointer(at("le_layer", "worker.name"), "le_worker_name")
    pair.bind_pointer(at("le_layer", "worker.run"), "le_process")
    pair.bind_pointer(le_radio("callbacks"), "advertiser_callbacks")
    pair.bind_pointer(le_radio("callbacks"), "le_link_callbacks")
    for index in range(2):
        handler = at("connections", f"[{index}].role_handler")
        pair.bind_pointer(handler, "lmp_slave")
        pair.bind_pointer(handler, "lmp_master")
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(POWER, "II", POWER, POWER)
        for offset in (-28, -20, -16, -12, -8, -4, LE_ENABLE):
            cpu.regs[offset] = 0x1234FEFE
    return pair


def slot_pair(elf, app, model=LePort, *, pair_type=RadioPair):
    pair = radio_pair(elf, app, model, pair_type=pair_type)
    instances = at("le_controller", "exchange.instances")
    length = size("LeExchange.instances")
    for cpu in pair.both:
        cpu.store(instances, b"\xff" * length)
    pair.call("le_radio_start", budget=20000)
    for cpu in pair.both:
        require(cpu.load(instances, length) == bytes(length), "LE instance table cleared")
        handlers = cpu.at("le_rx_irq"), cpu.at("le_event_irq")
        require(cpu.read(VECTORS+38*4, "II") == handlers, "LE vectors")
        require((cpu.regs[LE_BASE], cpu.regs[LE_END]) == (cpu.at(EXCHANGE), cpu.at(ACTIVE_SLOTS)),
                "LE exchange memory bounds")
    return pair


def check_dma_capacity(pair):
    # Fill both pools at once. Each unrounded packet budget is one byte
    # short of a word, so the final allocation must use a shorter payload.
    packets = []
    first = size("PacketPool") + size("Packet")
    for name, base, stride, count, full, last in (("le_rx_alloc", RX_POOL, 308, 7, 255, 248),
                                                  ("le_tx_alloc", TX_POOL, 296, 15, 251, 236)):
        def allocate(length):
            return pair.call(name, length, result=True)

        for index in range(count):
            data = allocate(full)
            require(data == base+first+index*stride, "Full-size LE packet stride")
            packets.append(data)
        require(not allocate(full) and not allocate(last+1), "LE packet capacity")
        data = allocate(last)
        require(data == base+first+count*stride, "LE packet tail")
        packets.append(data)
        require(not allocate(0), "Exhausted LE packet pool")

    for data in reversed(packets):
        pair.call("le_dma_release", data)
    free = size("PacketPool") + field("FreePacket.length")
    for base, capacity in ((RX_POOL, 2456), (TX_POOL, 4720)):
        require(pair.factory.read(base + free, "H") == (capacity,), "LE pool fully coalesced")


def test_slots(elf, app):
    pair = slot_pair(elf, app)
    check_dma_capacity(pair)
    for power, state, substate in ((0, 1, 1), (4, 3, 1), (9, 1, 0), (15, 6, 1), (4, 3, 2)):
        for cpu in pair.both:
            cpu.write(at("rf"), "H", power << 12)
            cpu.write(at("rf", "oscillator_offset"), "h", 200 - 25*power)
        first, second = (pair.call("le_slot_open", result=True, budget=20000)
                         for _ in range(2))
        require((first, second) == (SLOTS, SECOND_SLOT), "Both radio slots allocated")
        level = min(power, 9)
        settings = 0xF003C2 | (((1 << (level+1)) - 1) << 10)
        correction = int(((25*power - 200) << 20) / 24000)
        read = pair.factory.read
        for radio in (RADIOS, SECOND_RADIO):
            require(read(radio + field("LeRadio.frame.options"), "HHH") == (0x228, 0xBED6, 0x8E89),
                    "Advertising access")
            require(read(radio + field("LeRadio.frame.tx_toggle"), "8H") ==
                    (0, 0, 1, 1, 0, 0, 1, 1), "Initial bank state")
            require(read(radio + field("LeRadio.frame.crc"), "HH") == (0x5555, 0x55),
                    "Advertising CRC seed")
            require(read(radio + field("LeRadio.frame.frame_spacing"), "4H") ==
                    (0x8295, 26, 282, 6), "Slot priorities and spacing")
            require(read(radio + field("LeRadio.frame.tx_power"), "I")[0] == 0x7022D9 and
                    read(radio + field("LeRadio.frame.tx_settings"), "I")[0] == settings,
                    "LE transmit power table")
            require(read(radio + field("LeRadio.frame.pll"), "i")[0] == correction,
                    "LE oscillator correction")
            require(read(radio + field("LeRadio.configured_power"), "B")[0] == level,
                    "Clamp the power index")
            for head in (radio + field("LeRadio.received"), radio + field("LeRadio.control"),
                         radio + field("LeRadio.data")):
                require(read(head, "II") == (head, head), "Initialize a circular packet queue")
        for bank in range(2):
            for tx, name in enumerate(("rx", "tx")):
                packet = pair.call("le_dma_alloc", tx, 48, result=True)
                for cpu in pair.both:
                    cpu.write(le_radio(f"{name}[{bank}]"), "I", packet)
        for name in ("received", "control", "data"):
            for _ in range(3):
                packet = pair.call("le_dma_alloc", int(name != "received"), 60, result=True)
                pair.call("le_queue_push", le_radio(name), packet)
        request = pair.call("le_allocate", 24, result=True)
        for cpu in pair.both:
            cpu.write(first + field("LeSlot.power_control"), "I", request)
            cpu.write(request, "II", PAYLOAD, PAYLOAD)
            cpu.write(PAYLOAD, "II", request, request)
            cpu.write(le_radio("state", 1), "BB", state, substate)
        pair.call("le_slot_close", first, budget=20000)
        require(pair.factory.read(PAYLOAD, "II") == (PAYLOAD, PAYLOAD), "Power request released")
        resumed = 2 if state in (1, 3) and substate == 1 else substate
        require(pair.factory.read(le_radio("substate", 1), "B") == (resumed,),
                "Resume suspended slot")
        pair.call("le_slot_close", second, budget=20000)
        require(pair.factory.read(ACTIVE_SLOTS, "B") == (0,), "LE active slot count")
    counts, coverage = pair.results()
    # There are two hardware slots and two radio descriptors. A third
    # request must not displace either active connection.
    for name in ("le_slot_alloc", "le_radio_alloc"):
        pair = slot_pair(elf, app)
        for index in range(2):
            slot = pair.call("le_slot_open", result=True, budget=20000)
            require(slot == at("le_controller", f"exchange.slots[{index}]"),
                    "Fill the two hardware slots")
        before = pair.factory.load(EXCHANGE, 1272)
        expect_le_assert(pair, name)
        require(pair.factory.load(EXCHANGE, 1272) == before, "Existing LE descriptors preserved")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)

    pair = slot_pair(elf, app)
    for offset in (0, 0xfffe):
        actual = pair.call("le_offset", EXCHANGE+offset, result=True)
        require(actual == offset, "Representable LE DMA offset")
    expect_le_assert(pair, "le_offset", EXCHANGE+0xffff)
    extra, visited = pair.results()
    return counts + extra, coverage | visited


class ConnectionSetup(LePort):
    # Single-step just one transition to observe intermediate DMA writes.
    option_trace = None
    debug_index = None
    replace_parameters = False

    def mmio(self, address, width, write, value):
        if self.debug_index is not None and address == PORT-28 and not write:
            # The RF debug index comes from the register argument save area.
            # Change the argument at the gate read to detect a late fetch.
            slot = self.call_stack-8
            require(self.read(self.cpu.get_reg("sp"), "I") == (slot+4,), "LE debug cursor")
            require(self.read(slot, "I") == (self.debug_index,), "LE debug argument slot")
            self.write(slot, "I", self.debug_index ^ 0xffff)
            self.debug_index = None
        return super().mmio(address, width, write, value)

    def run(self, count):
        if self.option_trace is None:
            return super().run(count)
        ran = super().run(1)
        options, = self.read(le_radio("frame.options"), "H")
        if not self.option_trace or self.option_trace[-1] != options:
            self.option_trace.append(options)
        return ran

    def read_parameter(self, data, offset, *_):
        # Rebind the slot at the last parameter read. The PHY anchor is
        # taken from the slot again, while the frame belongs to radio 0.
        if data == PAYLOAD + field("LeParameters.crc"):
            self.write(SLOTS, "I", SECOND_RADIO)
        return self.read(data+offset, "H")[0]

    def set_instant(self, slot, instant, *_):
        require((slot, instant) == (self.at(SLOTS), 0), "Initial connection instant")
        require(self.read(le_radio("instant_valid"), "B") == (0x5a,),
                "Instant cleared before hardware update")
        require(self.read(le_radio("frame.anchor", 1), "H") == (0x1204,),
                "PHY anchor after slot change")
        # The frame already owns its access address and CRC. The later
        # window, period and channel reads use the live LLData record.
        require(self.load(le_radio("frame.access_address"), 4) == b"ABCD" and
                self.load(le_radio("frame.crc"), 4) == b"abc\0",
                "Connection identifiers published before setting the instant")
        if self.replace_parameters:
            self.write(PAYLOAD, "4s3sBHHHH5sBHH", b"WXYZ", b"xyz", 2, 3, 31, 0, 400,
                       bytes([1, 8, 0, 0, 16]), 0x69, 1000, 125)
        self.write(slot, "I", RADIOS)
        self.write(le_radio("state"), "B", 1)


def check_connection_setup(pair, *, replace_parameters=False):
    for cpu in pair.both:
        cpu.write(PAYLOAD, "4s3sBHHHH5sBHH", b"ABCD", b"abc", 1, 0, 32, 0, 200,
                  b"\xff"*5, 0xE5, 1000, 125)
        cpu.write(le_slot("phy[2]"), "B", 0)
        cpu.write(le_radio("frame.options"), "H", 0x200)
        cpu.write(le_radio("state"), "B", 3)
        cpu.write(le_radio("instant_valid"), "B", 0x5a)
        cpu.write(le_radio("frame.anchor", 1), "H", 0x1200)
        cpu.anchors[0, 0] = 0
        cpu.anchors[0, 14] = 0
        cpu.regs[44] = 123
        cpu.hook("bt_read16", cpu.read_parameter)
        cpu.hook("le_set_instant", cpu.set_instant)
        cpu.option_trace = []
        cpu.replace_parameters = replace_parameters
    pair.call("le_control", SLOTS, 6, PAYLOAD, budget=10000)
    for cpu in pair.both:
        require(cpu.option_trace == [0x200, 0x204, 4, 0xC04, 0x1C04], "Frame option write order")
        require(cpu.read(le_radio("state"), "B") == (7,),
                "Peripheral transition after instant update")
        require(cpu.read(le_radio("instant_valid"), "B") == (0,),
                "Instant validity after hardware update")
        require(cpu.load(le_radio("frame.access_address"), 4) == b"ABCD" and
                cpu.load(le_radio("frame.crc"), 4) == b"abc\0",
                "Original connection identifiers after the instant")
        if replace_parameters:
            require(cpu.read(le_radio("frame.channel_map"), "3H") == (0x801, 0, 0x70)
                    and cpu.load(le_radio("frame.frequency_index[1]"), 3) == bytes([0, 11, 36]),
                    "Late channel map")
            require(tuple(cpu.anchors[0, i] for i in (1, 4, 6)) == (62, 0x8005, 0x8909),
                    "Late interval, window offset and hop")
        cpu.option_trace = None


def test_control(elf, app):
    pair = slot_pair(elf, app, ConnectionSetup)
    pair.windows += (*variables("le_current_radio"), (PAYLOAD, 64))
    rng = random.Random(0x1E19960)
    for index in range(2):
        slot = pair.call("le_slot_open", result=True, budget=20000)

        def control(command, *args):
            try:
                pair.call("le_control", slot, command, *args, budget=10000)
            except AssertionError as exc:
                raise AssertionError(f"Slot {index} command {command}, {args}: {exc}") from exc

        content = rng.randbytes(64)
        for cpu in pair.both:
            cpu.store(PAYLOAD, content)
            cpu.write(le_radio("frame.tx0_pointer", index), "HH", 0x1000, 0x1100)
            cpu.store(le_radio("rx_enabled", index), bytes(range(12)))
        control(0, PAYLOAD)
        control(1, PAYLOAD+8)
        for kind in (0, 1, 4, 256):
            for command in (2, 3, 9, 13):
                control(command, kind, PAYLOAD+kind % 7)
        control(4, 249)
        control(5, 70, 0x11458)
        control(8, PAYLOAD)
        for command in (10, 11, 12, 14, 15, 16, 17, 18, 23, 24, 100):
            for value in (1, 251, 0, 0x123456):
                control(command, value)
        for valid in (0, 1):
            for cpu in pair.both:
                cpu.write(le_radio("received", index), "I",
                          PAYLOAD if valid else le_radio("received", index))
                cpu.regs[-28] = valid
            control(19, PAYLOAD)
            for debug_index in (0, 1, 0xFFFF, 0x10000, 0x13456, 0x89ABCDEF):
                for cpu in pair.both:
                    cpu.regs[24] = 0x12345678
                    cpu.debug_index = debug_index
                control(20, debug_index)
                require(all(cpu.debug_index is None for cpu in pair.both), "LE debug enable read")
                expected = ((debug_index & 0xFFFF) << 8 | 1) if valid else 0x12345678
                require(pair.factory.regs[24] == expected, "RF debug word and enable gate")
        for size in (0, 1, 4, 13, 31, 2):
            for cpu in pair.both:
                cpu.write(PAYLOAD, "B", size)
            control(21, PAYLOAD)
            control(22, PAYLOAD)
        for mode in (3, 1):
            for latency in (0, 23):
                for offset in (0, 1, 5):
                    for clock in (0, 2044, 2045, 2046, 2047, 2122):
                        for cpu in pair.both:
                            cpu.write(le_slot("phy[2]", index), "B", latency != 0)
                            cpu.write(le_radio("state", index), "B", mode)
                            cpu.write(PAYLOAD, "4s3sBHHHH5sBHH", b"ABCD", b"abc", 1, offset,
                                      32, latency, 200, b"\xff"*5, 0xE5, 1000, 125)
                            cpu.anchors[index, 0] = clock
                            cpu.anchors[index, 14] = 0
                            cpu.regs[44] = 123
                        control(6, PAYLOAD)
                        control(7, PAYLOAD)
        # At the exact endpoint the controller wraps its unsigned
        # remaining count and advances by one more interval.
        for clock, bits, offset, expected, skip in (
                (2044, 423, 1, 63, True), (2045, 423, 1, 0, False),
                (2046, 423, 1, 1, False), (2047, 423, 1, 66, True),
                (2045, 424, 0, 63, True), (2045, 423, 0xFFFF, 0x1FFFC, False)):
            for cpu in pair.both:
                cpu.write(PAYLOAD + field("LeParameters.window_offset"), "HH", offset, 32)
                cpu.write(PAYLOAD + field("LeParameters.hop_and_accuracy"), "B", 0xE5)
                cpu.anchors[index, 0] = 2046
                cpu.anchors[index, 14] = 0
                cpu.anchors[index, 3] = 8
                cpu.anchors[index, 4] = 0xF234
                cpu.anchors[index, 6] = 0
                cpu.regs[44] = 101
            pair.call("le_schedule_wrap", clock, bits, slot, PAYLOAD)
            anchor = pair.factory.anchors
            require(anchor[index, 0] == expected and anchor[index, 14] == 0x8000 | (expected >> 16),
                    "Connection anchor after advertising clock rollover")
            require(anchor[index, 4] == 0x7234 and anchor[index, 3] == (1 if skip else 8)
                    and anchor[index, 6] == (0x850A if skip else 0), "Skip first window")
    check_connection_setup(pair)
    check_connection_setup(pair, replace_parameters=True)
    return pair.results()


def test_sleep_clock(elf, app):
    pair = slot_pair(elf, app)
    for source, enabled in ((0, 0), (1, 1), (0, 1)):
        for hz, shift in ((32000, 0), (31250, 1), (32768, 3)):
            nominal = (32 << shift) * 480000000 // hz
            for error in (-481, 0, 239, 480):
                for usec in (0, 624, 625, 12499, 12500, 12501, 62500, 500000, 0xFFFFFFFE):
                    phase = (usec + error) & 0x7FF
                    for cpu in pair.both:
                        cpu.write(at("power", "source"), "B", source)
                        cpu.write(controller("rc_enabled"), "B3xB7xII", enabled, shift,
                                  nominal+error, hz)
                        cpu.regs[PHASE] = phase
                    elapsed = pair.call("radio_elapsed", usec, result=True)
                    if source or not enabled:
                        require(elapsed == (usec + phase//12) & 0xFFFFFFFF, "Untrimmed phase")
                    if not source:
                        drift = pair.rebuilt.call("low_power_trace_drift", usec)
                        require(drift == (elapsed - usec - phase//12) & 0xFFFFFFFF,
                                "RC drift before adding the radio phase")
    for i in range(2):
        slot = pair.call("le_slot_open", result=True, budget=20000)
        client = pair.call("radio_power_register", slot, PAYLOAD, result=True)
        require(pair.factory.read(client + field("PowerClient.context"), "II") == (slot, PAYLOAD),
                "Sleep client binding")
        require(pair.factory.read(at("power", "clients.previous"), "I") == (client,),
                "Client order")
        for cpu in pair.both:
            cpu.write(slot + field("LeSlot.power_control"), "I", client)
    for slot in (SLOTS, SECOND_SLOT):
        pair.call("le_slot_close", slot, budget=20000)
    require(pair.factory.read(POWER, "II") == (POWER, POWER), "Power list after slot close")
    return pair.results()
