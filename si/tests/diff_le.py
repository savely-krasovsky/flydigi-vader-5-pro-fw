"""BR23 LE exchange RAM, indirect anchor registers and event masks."""

import random
from pathlib import Path

from controller_start import bind_controller_entry, bind_workers, check_transport
from diff_ccm import Accelerator, PORT as CCM_PORT
from diff_kernel import KernelPair
from machine import IRQ_CONTROL, VECTORS, require
from memory import POOL_WINDOWS, Stacks

EXCHANGE = 0xF1E0
SLOTS = EXCHANGE + 16
RADIOS = SLOTS + 56
PAYLOAD = 0x12000
PORT = 0x1C801C
PHASE = 0x1CFC6C - PORT
WAKE = PHASE + 4
POWER = 0x11520
LE_ENABLE = 0x1CFC80 - PORT
LE_BASE = 0x1CFC84 - PORT
LE_END = 0x1CFCBC - PORT
LE_REGISTERS = (-28, -20, -16, -12, -8, -4, *range(0, 56, 4),
                PHASE, WAKE, LE_ENABLE, LE_BASE, LE_END)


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
        from p33 import READ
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
        self.accesses.append((reg, write, value))
        return value


class LePair(KernelPair):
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
        require(a.regs == b.regs and a.writes == b.writes, f"{name} controller registers")
        for machine in self.both:
            machine.accesses.clear()


def expect_le_assert(pair, name, entry, *args):
    """Observe the real assertion handler, including its permanent interrupt lock."""
    from kernel import LOCK_DEPTH

    for cpu in pair.both:
        def asserting(*_, cpu=cpu):
            cpu.terminated = True

        cpu.observe_call(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserting)
        cpu.cpu.set_reg("icfg", 0x300)
    pair.call(name, entry, *args, budget=50000)
    for cpu in pair.both:
        require(cpu.terminated and cpu.read(LOCK_DEPTH, "I") == (1,) and
                cpu.cpu.get_reg("icfg") == 0x100, f"Expected assertion lock in {name}")


def compare_radio(elf, app):
    pair = LePair(elf, app, ((EXCHANGE, 1272), (PAYLOAD, 512)), LePort)
    rng = random.Random(0x1E18530)
    for i in range(2):
        slot = pair.call("le_slot_alloc", 0x1E1A0C4, result=True)
        radio = pair.call("le_radio_alloc", 0x1E1A108, result=True)
        require(slot == SLOTS + i*28 and radio == RADIOS + i*596, "LE exchange layout")
        for cpu in pair.both:
            cpu.write(slot, "I", radio)
        pair.call("le_attach", 0x1E1A148, i, radio)
        pair.call("le_set_callbacks", 0x1E1A0BA, radio, PAYLOAD, PAYLOAD+128)
        require(pair.factory.read(EXCHANGE+2*i, "H") == (0x8000 | (radio-EXCHANGE),), "Instance")
        for index in range(17):
            value = rng.getrandbits(32)
            pair.call("le_anchor_write", 0x1E18530, slot, index, value)
            read = pair.call("le_anchor_read", 0x1E18678, slot, index, result=True)
            require(read == value, "Indirect anchor data")
        pair.call("le_anchor_stop", 0x1E1869E, slot)
        require(pair.factory.anchors[i, 14] == 0, "Stop clears the high anchor word")
        pair.call("le_enable_interrupts", 0x1E186F0, slot)
        for reg in (12, 16, 48):
            mask = 0x101 << i
            require(pair.factory.regs[reg] & mask == mask, "LE slot interrupt sources")
        pair.call("le_latency_disable", 0x1E188CE, slot)
        for start in (0, 1, 2, 65536, 65537, 0xFFFFFF, 0xFFFFFFFF):
            pair.call("le_enable", 0x1E18790, slot, start)
            now = pair.call("le_clock", 0x1E188F8, slot, result=True)
            require(now == (max(0, start-1) & 0xFFFFFF), "LE start clock")
        for name, pc in (("le_suspend", 0x1E186DA), ("le_resume", 0x1E187A0),
                         ("le_standby", 0x1E1A160), ("le_disable", 0x1E186A4)):
            for _ in range(2):
                for cpu in pair.both:
                    cpu.busy = 3
                pair.call(name, pc, slot)
        for held in range(0, 256, 32):
            for priority in (1, 31, 0, 7, 2, 32, 127, 255):
                for cpu in pair.both:
                    cpu.write(radio+591, "B", held | 9)
                    cpu.write(radio+94, "HH", 3, 4)
                pair.call("le_set_priority", 0x1E18624, radio, priority)
                level = priority & 31 if priority else 9
                require(pair.factory.read(radio+591, "B") == (held | level,), "LE priority level")
                fields = (3, 4) if held & 32 else (priority, priority)
                require(pair.factory.read(radio+94, "HH") == fields, "LE frame priority hold")
                pair.call("le_hold", 0x1E188C2, radio, priority)
        for index in (0, 1, 2, 255):
            bank = int(index != 0)
            for length in (0, 1, 2, 27, 251, 255):
                for header in (*range(0, 1024, 47), 0xFFFF):
                    control = rng.randbytes(12)
                    sequence, override = rng.randrange(2), rng.randrange(2)
                    for cpu in pair.both:
                        cpu.store(radio+18, control)
                        cpu.write(slot+16, "B", sequence)
                        cpu.write(slot+24, "B", override)
                        cpu.write(PAYLOAD+12, "HB", header, length)
                    pair.call("le_prepare_tx", 0x1E18576, slot, PAYLOAD, index)
                    other = 2 * (1 - bank)
                    for field in (0, 4, 8):
                        offset = field + other
                        require(pair.factory.load(radio+18+offset, 2) == control[offset:offset+2],
                                "Inactive transmit bank")
                    address = control[2*bank:2*bank+2]
                    if length:
                        address = (PAYLOAD+16-EXCHANGE).to_bytes(2, "little")
                    require(pair.factory.load(radio+18+2*bank, 2) == address, "Transmit DMA offset")
    for address in (0, RADIOS, RADIOS+596):
        pair.call("le_radio_free", 0x1E19FDA, address)
    for _ in range(128):
        values = [rng.getrandbits(32) for _ in range(4)]
        for cpu in pair.both:
            cpu.regs.update(zip((12, 20, 48, 52), values))
        pending = pair.call("le_event_pending", 0x1E18646, result=True)
        a, b, c, d = values
        require(pending == bool((a & b | c & d) & 255), "LE events")
    return pair.results()


DMA = ((EXCHANGE, 0x2140), (0x7310+420, 8))
RX_POOL, TX_POOL = EXCHANGE+0x4F0, EXCHANGE+0xEAC


def start_dma(pair):
    # Isolated queue tests have no radio port. The slot tests execute the
    # complete radio startup, including the pool and vector setup.
    for device in pair.both:
        device.store(EXCHANGE, bytes(16))
    for offset, pool, size in ((420, RX_POOL, 2492), (424, TX_POOL, 4756)):
        ptr = pair.call("packet_pool_init", 0x1E0ED9E, pool, size, result=True)
        require(ptr == pool, "LE DMA pool")
        for device in pair.both:
            device.write(0x7310+offset, "I", ptr)
    pair.check("LE pool setup")


def check_dma_selection(pair):
    """An absent pool is fatal only if it is the requested direction."""
    class MissingPool(Exception):
        pass

    def asserted(*args):
        raise MissingPool

    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserted)
    for transmit, pool in enumerate((RX_POOL, TX_POOL)):
        field = 0x7310 + 420 + 4 * transmit
        for cpu in pair.both:
            cpu.write(field, "I", 0)
        other = pair.call("le_dma_alloc", 0x1E0E4D2, 1 - transmit, 32, result=True)
        require(other and (other >= TX_POOL) != transmit, "DMA pool selection")
        pair.call("le_dma_release", 0x1E0E596, other)
        for cpu in pair.both:
            try:
                cpu.call(cpu.symbols.get("le_dma_alloc", 0x1E0E4D2), transmit, 32)
            except MissingPool:
                continue
            raise AssertionError("Missing DMA pool assertion")
        pair.check("LE missing DMA pool")
        for cpu in pair.both:
            cpu.write(field, "I", pool)


def compare_queue(elf, app):
    queue, flag = 0x18000, 0x18010
    pair = KernelPair(elf, app, (*DMA, (queue, 20)))
    content = random.Random(0x1E1A710).randbytes(0x2140)
    for machine in pair.both:
        machine.store(EXCHANGE, content)
        machine.write(queue, "II", queue, queue)
    start_dma(pair)
    for transmit in (0, 1):
        for size in (1, 37, 259, 271):
            allocated = []
            while True:
                packet = pair.call("le_dma_alloc", 0x1E0E4D2, transmit, size+8, result=True)
                if not packet:
                    break
                require((packet >= TX_POOL) == transmit, "DMA direction")
                allocated.append(packet)
                pair.call("le_queue_push", 0x1E0E598, queue, packet)
            require(allocated, "Empty DMA pool")
            for expected in allocated[:len(allocated)//2]:
                first = pair.call("le_queue_pop", 0x1E0E5D6, queue, result=True)
                require(first == expected, "DMA FIFO")
                pair.call("le_dma_release", 0x1E0E596, first)
            pair.call("le_queue_clear", 0x1E0EA7C, queue, budget=100000)
            pair.call("le_set_flag", 0x1E0E5B4, flag, size)
            require(pair.call("le_queue_pop", 0x1E0E5D6, queue, result=True) == 0, "Clear DMA")
    # The queue links are inside the DMA buffers. Release out of allocation
    # order to leave holes on both sides before coalescing the pool again.
    for transmit in (0, 1):
        packets = [pair.call("le_dma_alloc", 0x1E0E4D2, transmit, 64, result=True)
                   for _ in range(5)]
        require(all(packets), "DMA fragment allocation")
        for index in (1, 3, 0, 4, 2):
            pair.call("le_queue_push", 0x1E0E598, queue, packets[index])
        pair.call("le_queue_clear", 0x1E0EA7C, queue)
        pair.call("le_queue_clear", 0x1E0EA7C, queue)
        whole = pair.call("le_dma_alloc", 0x1E0E4D2, transmit, 512, result=True)
        require(whole == packets[0], "Coalesced DMA storage")
        pair.call("le_dma_release", 0x1E0E596, whole)
    check_dma_selection(pair)
    return pair.results()


PROBE, SENT = 0x1DFE010, 0x1DFE012
CALLBACKS = PAYLOAD+256


def prepare_tx(pair):
    start_dma(pair)
    for cpu in pair.both:
        cpu.write(SLOTS, "I", RADIOS)
        cpu.write(RADIOS+490, "H", 251)
        cpu.write(RADIOS+472, "II", 123, CALLBACKS)
        cpu.write(CALLBACKS, "III", 0, PROBE, 0)
        for head in (RADIOS+400, RADIOS+408):
            cpu.write(head, "II", head, head)
        cpu.hook(PROBE, lambda context, packet, *_, m=cpu: m.events.append(("probe", context, packet)))
        cpu.hook(SENT, lambda context, *_, m=cpu: m.events.append(("sent", context)))
        cpu.store(PAYLOAD, bytes(range(256)))


def compare_tx_failure(elf, app):
    # The original controller writes at offsets 8 through 14 even when
    # its TX pool has no space. Keep this path in an isolated RAM image.
    class TxAssertion(Exception):
        pass

    def asserted(*args):
        raise TxAssertion

    pair = LePair(elf, app, (*DMA, (0, 16)), LePort)
    prepare_tx(pair)
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserted)
    for _ in range(20):
        if not pair.call("le_tx_alloc", 0x1E19F20, 251, result=True):
            break
    else:
        raise AssertionError("Expected to exhaust the TX pool")

    for name, pc, callback in (("le_send_control", 0x1E19F5C, SENT), ("le_send_data", 0x1E1A7CC, 0)):
        for length in (252, 27):
            args = (SLOTS, callback, 2, PAYLOAD, length) if callback else (SLOTS, 2, PAYLOAD, length)
            for cpu in pair.both:
                cpu.store(0, bytes([0xA5])*16)
                try:
                    cpu.call(cpu.symbols.get(name, pc), *args)
                except TxAssertion:
                    continue
                raise AssertionError(f"Missing {name} assertion")
            pair.check("LE TX failure")
            expected = bytearray([0xA5])*16
            if length <= 251:
                expected[8:12] = callback.to_bytes(4, "little")
                expected[12:15] = bytes((0xA0, 0xA5, length))
            require(pair.factory.load(0, 16) == expected, "TX failure header in low RAM")
    return pair.results()


def compare_tx_transitions(elf, app):
    # Route an isolated frame through the I/O model so the radio can
    # change all three status bits between the two sets of reads.
    class SwitchingRadio(LePort):
        def mmio(self, address, width, write, value):
            offset = address - PORT
            if offset == 338:
                return 6
            if offset == 492:
                if write:
                    self.events.append(("lock", value))
                return 0
            if offset in (14, 100, 101):
                field, size, status = self.reads.pop(0)
                require((field, size) == (offset, width) and not write, "TX snapshot order")
                return status
            return super().mmio(address, width, write, value)

    pair = KernelPair(elf, app, ((SLOTS, 28),), SwitchingRadio)
    for cpu in pair.both:
        cpu.write(SLOTS, "I", PORT)
        cpu.hook(cpu.symbols.get("le_tx_refresh", 0x1E18FE4),
                 lambda slot, bank, empty, _, m=cpu: m.events.append((slot, bank, empty)))

    for before in range(8):
        for after in range(8):
            for cpu in pair.both:
                cpu.reads = []
                for bits in (before, after):
                    cpu.reads.extend(((14, 2, 0xFFFE | (bits & 1)),
                                      (100, 1, 0xFE | (bits >> 1 & 1)),
                                      (101, 1, 0xFE | (bits >> 2))))
            pair.call("le_tx_service", 0x1E191A4, SLOTS)
            chosen = after if (before ^ after) in (1, 3, 7) else before
            first = chosen & 1
            refresh = [(SLOTS, bank, chosen >> (bank + 1) & 1) for bank in (first, first ^ 1)]
            for cpu in pair.both:
                require(not cpu.reads and cpu.events == [("lock", 1), *refresh, ("lock", 0)],
                        f"TX transition {before} to {after}")
    return pair.results()


def compare_tx(elf, app):
    pair = LePair(elf, app, (*DMA, (PAYLOAD, 272)), LePort)
    prepare_tx(pair)
    rng = random.Random(0x1E191A4)
    for cpu in pair.both:
        cpu.anchors[0, 2] = 0xFFFF

    def service():
        pair.call("le_tx_service", 0x1E191A4, SLOTS)
        require(pair.factory.events == pair.rebuilt.events, "Radio completion order")

    for i in range(64):
        for cpu in pair.both:
            cpu.write(RADIOS+338, "B", (0, 2, 5, 8)[i % 4])
            cpu.write(RADIOS+342, "B", i & 1)
        for n in (0, 1, 27, 251):
            pair.call("le_send_data", 0x1E1A7CC, SLOTS, i % 4, PAYLOAD, n)
            pair.call("le_send_control", 0x1E19F5C, SLOTS, SENT, 3, PAYLOAD, n)
        for _ in range(5):
            state = rng.choice((6, 7))
            toggle, first, second, data, control, lock = (rng.randrange(2) for _ in range(6))
            for cpu in pair.both:
                cpu.write(RADIOS+338, "B", state)
                cpu.write(RADIOS+14, "H", toggle)
                cpu.write(RADIOS+100, "BB", first, second)
                cpu.write(RADIOS+492, "I", lock)
                cpu.write(RADIOS+500, "BB", data, control)
            service()
        for _ in range(6):
            for cpu in pair.both:
                cpu.write(RADIOS+100, "BB", 1, 1)
                cpu.write(RADIOS+492, "I", 0)
                cpu.write(RADIOS+500, "BB", 0, 0)
            service()
        require(pair.factory.read(RADIOS+384, "2I") == (0, 0), "Busy transmitter")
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
            self.events.append(("dma", source, self.load(source, length)))
            self.store(destination, bytes(range(255, 255-length, -1)))
        return response

    def check_dma(self, other):
        require(self.events == other.events, "CCM input and callbacks")
        require(self.io == other.io, "CCM transfer parameters and DMA addresses")


def compare_tx_dma(elf, app):
    pair = KernelPair(elf, app, (*DMA, (PAYLOAD, 272)), RadioDma)
    prepare_tx(pair)
    for machine in pair.both:
        machine.write(RADIOS+417, "BB", 1, 7)
        machine.write(RADIOS+420, "I", 0x12345678)
        machine.store(RADIOS+428, bytes(range(24)))
    for state in (6, 7):
        for llid in (1, 2):
            for length in (0, 1, 27, 251):
                for cpu in pair.both:
                    cpu.write(RADIOS+338, "B", state)
                    cpu.write(RADIOS+100, "BB", 1, 1)
                    cpu.io.clear()
                pair.call("le_send_data", 0x1E1A7CC, SLOTS, llid, PAYLOAD, length)
                packet, = pair.factory.read(RADIOS+384, "I")
                require(packet and pair.factory.read(packet+14, "B") == (length+4,), "LE MIC size")
                require(pair.factory.load(packet+16+length, 4) == bytes.fromhex("11223344"),
                        "LE result placement")
                pair.factory.check_dma(pair.rebuilt)
    return pair.results()


LAYER = 0xEFAC
LINK = 0x18800
ACL = PAYLOAD + 512


def register_link(machine, handle=0x50):
    machine.write(LAYER+34, "B", 1)
    machine.write(LAYER+36, "II", LINK+44, LINK+44)
    machine.write(LINK, "I", SLOTS)
    machine.write(LINK+44, "II", LAYER+36, LAYER+36)
    machine.write(LINK+112, "H", handle)
    machine.write(LINK+124, "II", LINK+124, LINK+124)


def compare_link(elf, app):
    from diff_memory import MemoryPair
    from memory import Stacks

    windows = (*DMA, (LAYER, 44), (LINK, 304), (ACL, 512),
               (0x4FB8, 12), (0x117A8, 8), (0x28000, 0x3F00), (0x2CC00, 0x3380))
    pair = MemoryPair(elf, app, windows, Stacks)
    for machine in pair.both:
        machine.start_stacks()
    prepare_tx(pair)
    pair.call("le_find", 0x1E1AF84, 0x50, result=True)
    for cpu in pair.both:
        register_link(cpu)
        cpu.store(ACL+4, bytes(range(256))*2)
    for instant in (0, 1, 0x100, 0x7FFE, 0xFFFF):
        for distance in (-4, -1, 0, 1, 2, 0x7FFE, 0x7FFF, 0x8000, 0xFFFF):
            pair.call("le_instant_passed", 0x1E1B480, instant,
                      (instant - distance) & 0xFFFF, result=True)
    for handle in (0, 0x50, 0x51, 0xFFF):
        pair.call("le_find", 0x1E1AF84, handle, result=True)
        if handle != 0x50:
            pair.call("le_send_acl", 0x1E1C338, handle, ACL, 27)
    for flag in range(16):
        for limit in (27, 64, 251):
            for length in (0, 1, limit-1, limit, limit+1, 297):
                for cpu in pair.both:
                    cpu.write(ACL, "HH", flag << 12 | 0x50, length)
                    cpu.write(LINK+284, "H", limit)
                pair.call("le_push_acl", 0x1E1C6D0, ACL, budget=50000)
                pending, = pair.factory.read(LINK+124, "I")
                count = max(1, (length+limit-1)//limit)
                require(pair.factory.read(pending+8, "B") == (count,), "LE fragment accounting")
                require(pair.rebuilt.load(pending, 12) == pair.factory.load(pending, 12),
                        "Outstanding ACL descriptor")
                for i in range(count):
                    p = pair.call("le_queue_pop", 0x1E0E5D6, RADIOS+408, result=True)
                    size = min(length-i*limit, limit)
                    head = 1 if i or flag & 1 else 2
                    require(pair.factory.read(p+12, "HB") == (head << 4, size), "LE fragment")
                    require(pair.factory.load(p+16, size) ==
                            pair.factory.load(ACL+4+i*limit, size), "LE payload")
                    pair.call("le_dma_release", 0x1E0E596, p)
                for cpu in pair.both:
                    cpu.write(LINK+124, "II", LINK+124, LINK+124)
                pair.call("free", 0x1E2E340, pending)
    return pair.results()


def compare_receive(elf, app):
    from diff_hci import TransportPair, launch_hci_task
    from diff_tasks import boot

    pair = boot(elf, app, pair_type=TransportPair)
    pair.windows += (*DMA, (LINK, 304), (PAYLOAD, 128), (LAYER, 44), (pair.pointer, 4))
    start_dma(pair)
    launch_hci_task(pair)
    pair.attach()
    for cpu in pair.both:
        register_link(cpu, 0x345)
    for llid in range(4):
        for length in (0, 1, 27, 251):
            packet = pair.call("le_dma_alloc", 0x1E0E4D2, 0, 25+length, result=True)
            for cpu in pair.both:
                cpu.write(packet+8, "HB", llid << 4 | 0x30F, length)
                cpu.store(packet+21, b"abcd"+bytes(range(length)))
            pair.call("le_receive_data", 0x1E1C50A, LINK, packet)
            handle = 0x345 | llid << 12
            if llid not in (1, 2):
                # The dispatcher skips these packets. The lower-level
                # delivery function keeps the second header byte intact.
                require(pair.factory.load(packet+21, 4) == b"abcd", "Invalid ACL type forwarded")
                pair.call("le_deliver_acl", 0x1E1B43A, LINK, packet)
                handle = ord("b") << 8 | 0x45
            if length:
                pair.call("task_wait", 0x2646, PAYLOAD, result=True)
                require(pair.factory.read(PAYLOAD, "III") ==
                        (0x400002, packet+21, length+4), "Received ACL message")
                require(pair.factory.read(packet+21, "HH") ==
                        (handle, length), "Received ACL header")
            else:
                require(pair.factory.load(packet+21, 4) == b"abcd", "Empty ACL header written")
            pair.call("le_release_acl", 0x1E1A880, packet+21)

    # Isolate the Central LLID switch from the delivery function. Even a
    # valid termination PDU must not reach the Peripheral control handler.
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("le_deliver_acl", 0x1E1B43A),
                 lambda link, packet, *_, m=cpu: m.events.append(("acl", link, packet)))
        cpu.hook(cpu.symbols.get("le_packet", 0x1E1B55A),
                 lambda link, packet, *_, m=cpu: m.events.append(("peripheral", link, packet)))
        cpu.store(PAYLOAD+25, b"\x02\x13")
    for flags in (0, 0xFFCF):
        for llid in range(4):
            for cpu in pair.both:
                cpu.write(PAYLOAD+8, "HB", flags | llid << 4, 2)
            pair.call("le_receive_data", 0x1E1C50A, LINK, PAYLOAD)
            expected = [("acl", LINK, PAYLOAD)] if llid in (1, 2) else []
            require(pair.factory.events == pair.rebuilt.events == expected,
                    f"Central receive LLID {llid} with flags {flags:#x}")
    return pair.results()


def compare_routing(elf, app):
    from baseband import FRAME, USER, LINK as CLASSIC
    from diff_memory import MemoryPair
    from memory import Stacks

    classic = 0x11394
    windows = (*DMA, (LAYER, 44), (LINK, 304), (CLASSIC, 1024), (0xA95C, 15360),
               (classic, 376), (0x4FB8, 12), (0x117A8, 8), (0x2CC00, 0x3380))
    pair = MemoryPair(elf, app, windows, Stacks)
    for machine in pair.both:
        machine.start_stacks()
    prepare_tx(pair)
    pair.call("bulk_start", 0x1E1F90C)
    for cpu in pair.both:
        register_link(cpu)
        cpu.write(LINK+284, "H", 27)
        cpu.write(classic+88, "H", 0x50)
        cpu.write(classic+116, "I", CLASSIC)
        cpu.write(CLASSIC+228, "I", FRAME)
        cpu.write(USER, "II", USER, USER)
        cpu.write(ACL, "HH4s", 0x2050, 4, b"Test")
    pair.call("controller_receive", 0x1E181D8, 2, ACL, 8)
    require(pair.factory.read(USER, "I") == (USER,), "LE takes precedence")
    pair.call("controller_route_acl", 0x1E184DC, ACL, 8)
    require(pair.factory.read(USER, "I") != (USER,), "Shared handle route")
    for cpu in pair.both:
        cpu.write(LAYER+34, "B", 0)
    pair.call("controller_receive", 0x1E181D8, 2, ACL, 8)
    for cpu in pair.both:
        cpu.write(classic+88, "H", 0)
    pair.call("controller_receive", 0x1E181D8, 2, ACL, 8)
    return pair.results()


def compare_events(elf, app):
    from board import CONTROLLER
    from diff_hci import start_controller

    pair = start_controller(elf, app)
    config, hci, layer = 0x4E04, 0x4D58, 0xEFAC
    link, packet, fields, message = 0x18200, 0x18400, 0x18500, 0x18580
    host, pool, events = 0x18600, 0x18700, 0xEFD8
    pair.windows += ((hci, 160), (config, 168), (layer, 560), (link, 0x800), (0xF1DC, 1))
    pair.call("packet_pool_init", 0x1E0ED9E, events, 512, result=True)
    pair.call("buffer_init", 0x1E2AFD6, pool, 512, result=True)
    for cpu in pair.both:
        cpu.write(layer, "II", events, events)
        cpu.write(layer+16, "I", 0x4D40)
        cpu.write(CONTROLLER+508, "I", host)
        cpu.write(host, "III", pool, pool, 1)
        cpu.write(link+112, "H", 0x245)
        cpu.write(link+28, "HHH", 36, 2, 300)
        cpu.store(packet+25, bytes(range(16)))
        cpu.store(fields, b"1Hc08\0")
        cpu.write(0xF1DC, "B", 25)
    pair.call("le_accept_init", 0x1E1BEFC)

    def notified():
        require(pair.factory.read(layer+29, "BB") == (1, 0), "LE worker readiness")
        pair.call("task_wait", 0x2646, message, result=True)
        require(pair.factory.read(message, "I") == (255,), "LE controller wake")
        for cpu in pair.both:
            cpu.write(layer+29, "BB", 0, 2)

    def meta(payload):
        notified()
        event = pair.call("packet_pop", 0x1E0E8DE, events, result=True)
        require(event and pair.factory.load(event, len(payload)+2) == bytes([62, len(payload)])+payload,
                "LE meta event")
        pair.call("packet_release", 0x1E0E4FE, event)

    def h4(payload):
        event = pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
        if payload:
            require(event and pair.factory.load(event+1, len(payload)) == payload, "HCI event")
            pair.call("buffer_release", 0x1E2AD56, event)
        else:
            require(not event, "Suppressed event")

    for enabled in (False, True):
        for subevent in range(1, 65):
            mask = (1 << (subevent-1)).to_bytes(8, "little")
            for cpu in pair.both:
                cpu.write(hci+7, "B", 0x20 if enabled else 0xDF)
                cpu.store(config, mask)
            for number in (subevent % 64+1, subevent):
                sent = pair.call("le_meta_event", 0x1E1A964, number, fields,
                                 0x22, 0x245, packet+26, result=True)
                require(sent == (enabled and number == subevent), "LE event mask")
                if sent:
                    meta(bytes([number, 0x22, 0x45, 2])+bytes(range(1, 9)))
    for cpu in pair.both:
        cpu.store(config, bytes([255])*8)
        # The failure path reserves six addresses and clears only the first.
        cpu.store(cpu.call_stack-64, b"\xA5"*36)
    pair.call("le_connection_complete", 0x1E1BA02, 0, 2)
    for cpu in pair.both:
        require(cpu.load(cpu.call_stack-64, 36) == bytes(6)+b"\xA5"*30,
                "Connection failure address workspace")
    meta(b"\x01\x02"+bytes(17))
    for cpu in pair.both:
        cpu.write(link+11, "B6s", 1, b"123456")
        cpu.write(link+53, "BB", 1, 4)
    pair.call("le_connection_complete", 0x1E1BA02, link, 0)
    meta(bytes.fromhex("01 00 4502 01 01")+b"123456"+bytes.fromhex("2400 0200 2c01 04"))
    pair.call("le_update_success", 0x1E1AA3A, link)
    meta(bytes.fromhex("03 00 4502 2400 0200 2c01"))
    for result, status in enumerate((0, 1, 2, 0x1A, 0x22)):
        if result < 4:
            pair.call("le_update_complete", 0x1E1A9F0, link, packet, result)
            meta(bytes([3, status])+bytes.fromhex("4502 2400 0200 2c01"))
        if result in (0, 3):
            pair.call("le_features_complete", 0x1E1AC94, link, packet, result)
            meta(bytes([4, status, 0x45, 2])+bytes(range(1, 9)))
        pair.call("le_refresh_complete", 0x1E1AD26, link, packet, result)
        h4(bytes([48, 3, status, 0x45, 2]))
        for encrypted, secure in ((0, 0), (2, 0), (1, 1)):
            for cpu in pair.both:
                cpu.write(link+59, "B", encrypted)
                cpu.write(hci+145, "B", secure)
            pair.call("le_encryption_change", 0x1E1ACCA, link, packet, result)
            h4(None if secure else bytes([8, 4, status, 0x45, 2, int(bool(encrypted))]))
    for cpu in pair.both:
        cpu.write(link+52, "B", 6)
    pair.call("le_connection_failed", 0x1E1AACE, link)
    notified()
    h4(bytes.fromhex("05 04 00 4500 3e"))
    pair.call("le_disconnected", 0x1E1AAA6, link, 0x13)
    h4(None)

    class UnexpectedResult(Exception):
        pass

    def asserted(*_):
        raise UnexpectedResult

    for cpu in pair.both:
        cpu.write(hci+145, "B", 0)
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserted)
    # Rejections require a packet. Only selected procedures can time out.
    for name, address, result in (("le_update_complete", 0x1E1A9F0, 4),
                                  ("le_features_complete", 0x1E1AC94, 2),
                                  ("le_encryption_change", 0x1E1ACCA, 1),
                                  ("le_refresh_complete", 0x1E1AD26, 2)):
        for cpu in pair.both:
            try:
                cpu.call(cpu.symbols.get(name, address), link, 0, result)
            except UnexpectedResult:
                continue
            raise AssertionError(f"Missing {name} assertion")
        pair.check(f"{name} assertion")
    return pair.results()


def compare_config(elf, app):
    from diff_memory import MemoryPair
    from memory import Stacks

    config, count = 0x4E04, 0xF1DC
    pair = MemoryPair(elf, app, ((config-8, 176), (count, 1), (0x6EC4, 18), (LAYER, 44),
                                 (LINK, 304), (PAYLOAD, 40), (0x4FB8, 12), (0x117A8, 8),
                                 (0x28000, 0x3F00), (0x2CC00, 0x3380)), Stacks)
    for cpu in pair.both:
        cpu.start_stacks()
        register_link(cpu)
        cpu.store(LINK+34, b"abcde")
    for handle in (0, 0x50, 0xF050, 0x51):
        for cpu in pair.both:
            cpu.write(PAYLOAD, "HH", handle, 0x456)
            cpu.store(PAYLOAD+8, bytes(5))
        pair.call("le_write_default_length", 0x1E1C4E6, PAYLOAD)
        status = pair.call("le_read_channels", 0x1E1C4B8, PAYLOAD+8, PAYLOAD, result=True)
        require(status == (0 if handle & 4095 == 0x50 else 2), "Channel map handle")
        require(pair.factory.load(PAYLOAD+8, 5) == (bytes(5) if status else b"abcde"), "Channel map")

    pair.call("le_accept_init", 0x1E1BEFC)

    def address(kind, number):
        for cpu in pair.both:
            cpu.write(PAYLOAD, "B6s5s", kind, number.to_bytes(6, "big"), b"abcde")

    def add(kind, number):
        address(kind, number)
        pair.call("le_accept_add", 0x1E1C3EC, PAYLOAD, budget=20000)

    def remove(kind, number, expected):
        address(kind, number)
        status = pair.call("le_accept_remove", 0x1E1C440, PAYLOAD, result=True, budget=20000)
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
    pair.call("le_accept_init", 0x1E1BEFC)
    remove(1, 1, 0x12)

    # Keep the released bytes intact to reach the successful second
    # comparison. The first matching address has the other address type.
    add(1, 42)
    add(0, 42)
    head = config+148
    first, last = pair.factory.read(head, "II")
    require(first != last and head not in (first, last), "Two accept-list records")
    for cpu in pair.both:
        def hold_record(record, *_, machine=cpu):
            link = record+8
            require(machine.read(link, "II") == (link, link), "Released record still linked")
            machine.events.append((link, *machine.read(head, "II")))

        cpu.hook(cpu.symbols.get("le_release", 0x1E0E8BE), hold_record)
    remove(1, 42, 0)
    require(pair.factory.events == pair.rebuilt.events == [(first, last, last), (last, head, head)],
            "Accept-list successor and unlink order")
    require(pair.factory.read(count, "B") == (0,), "Accept-list count after both removals")

    # The normal allocator halts on failure. Force a NULL return here to
    # check the accept list's own guard before it copies the command.
    class AllocationFailed(Exception):
        pass

    def no_entry(size, *_):
        require(size == 20, "Accept list allocation size")
        return 0

    def asserted(*_):
        raise AllocationFailed

    before = pair.factory.read(count, "B")
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("le_allocate", 0x1E0E602), no_entry)
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserted)
        try:
            cpu.call(cpu.symbols.get("le_accept_add", 0x1E1C3EC), PAYLOAD)
        except AllocationFailed:
            require(cpu.read(count, "B") == before, "Failed allocation changed the accept list")
            continue
        raise AssertionError("Missing accept list allocation assertion")
    pair.check("LE accept list allocation failure")
    return pair.results()


def compare_commands(elf, app):
    from diff_ccm import BlockPort

    config, table, capture = 0x4E04, 0x18300, 0x1DF8400
    pair = KernelPair(elf, app, ((config-8, 176), (PAYLOAD, 64), (LAYER, 44), (LINK, 304),
                                 (0xF1DC, 1)), BlockPort)
    for cpu in pair.both:
        register_link(cpu)
        cpu.store(LINK+34, b"abcde")
        cpu.write(0xE570, "I", table)
        cpu.write(table+24, "I", capture)
        cpu.hook(capture, lambda kind, data, length, _, m=cpu:
                 m.events.append((kind, m.load(data, length))))
        cpu.write(config+64, "BxH", 8, 27)
        cpu.store(config+34, b"\x21"+bytes(7))
        cpu.samples = list(reversed(range(8)))
        for i in range(4):
            cpu.regs[12+i*4] = int.from_bytes(bytes(range(4*i, 4*i+4)), "little")

    def execute(command, data):
        for cpu in pair.both:
            cpu.store(PAYLOAD, data)
            cpu.io.clear()
        opcode = 0x2000+command
        result = pair.call("le_command", 0x1E1C6F4, opcode, PAYLOAD, len(data), result=True)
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
               0x1E: b"\0", 0x23: bytes(5), 0x24: b"\0", 0x2F: bytes.fromhex("00 fb00 4808 fb00 4808")}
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


def compare_timing(elf, app):
    rng = random.Random(0x1E19754)
    pair = LePair(elf, app, ((EXCHANGE, 1272), (PAYLOAD, 64), (0x493C, 1028)), LePort)
    for i in range(2):
        slot, radio = SLOTS+i*28, RADIOS+i*596
        initial = rng.randbytes(596)
        for cpu in pair.both:
            cpu.write(slot, "I", radio)
            cpu.store(radio, initial)
        for channels in (0, (1 << 37)-1, (1 << 40)-1, *(1 << n for n in range(37)),
                         *(rng.getrandbits(40) for _ in range(64))):
            for cpu in pair.both:
                cpu.store(PAYLOAD, channels.to_bytes(5, "little"))
            pair.call("le_set_channels", 0x1E19754, radio, PAYLOAD)
            active = bytes(n for n in range(37) if channels & (1 << n))
            enabled = len(active)
            require(pair.factory.read(radio+50, "H")[0] >> 5 == enabled, "Channel table size")
            offsets = bytes((*range(2, 24, 2), *range(26, 78, 2), 0, 24, 78))
            require(pair.factory.load(radio+104, 40) == bytes(range(40)), "LE channel numbers")
            require(pair.factory.load(radio+184, 40) == offsets, "Data and advertising frequencies")
            require(pair.factory.load(radio+144, enabled) == active, "Enabled channel order")
            require(pair.factory.load(radio+224, enabled) == bytes(offsets[n] for n in active),
                    "Enabled channel frequencies")
            require(pair.factory.load(radio+261, 3) == offsets[-3:], "Advertising frequencies")
        for policy in (0, 1, 2, 3, 4, 255):
            for cpu in pair.both:
                cpu.write(radio+60, "H", 0xFFFF)
            pair.call("le_set_filter", 0x1E1A2E8, radio, policy)
            expected = 0xE7 | (policy << 3 if policy < 4 else 0)
            require(pair.factory.read(radio+60, "H") == (expected,), "Scan and connection filters")
        for kind in (0, 1, 2, 255):
            address = rng.randbytes(6)
            for cpu in pair.both:
                cpu.store(PAYLOAD+1, address)
            pair.call("le_peer_address", 0x1E18D0C, radio, kind, PAYLOAD+1)
            require(pair.factory.load(radio+367, 7) == bytes([bool(kind)]) + address,
                    "LE peer identity")
            require(pair.factory.load(radio+76, 6) == address, "LE address comparator")
        for mask in range(8):
            pair.call("le_set_adv_channels", 0x1E1A324, slot, mask)
            selected = [37+n for n in range(3) if mask & (1 << n)]
            first = selected[0] if selected else 0
            step = selected[1] - first if len(selected) > 1 else 0
            flags = (0 if mask & 1 else 64) | (128 if mask & 4 else 0)
            require(pair.factory.anchors[i, 6] == 0x4000 | step << 8 | flags | first,
                    "Advertising channel order")
        for offset in (0, 1, 3, 0x7FFF, 0x8000, 0xFFFFFFFF):
            pair.call("le_set_offset", 0x1E1994E, slot, offset)
            require(pair.factory.anchors[i, 4] == (0x8000 | offset if offset else 0),
                    "A zero slot offset disables the anchor")
        for usec in (-0x80000000, -626, -625, -624, 0, 624, 625, 0x7FFFFFFF):
            period = (abs(usec) // 625) * (-1 if usec < 0 else 1)
            for enable in (0, 1):
                pair.call("le_set_period", 0x1E1985C, slot, usec & 0xFFFFFFFF, enable)
                require(pair.factory.anchors[i, 1] == period & 0xFFFF, "Whole 625 us slots")
                high = (period >> 16 | enable << 15) & 0xFFFFFFFF
                require(pair.factory.anchors[i, 15] == high, "Signed period high word")
        for duration in (0, 1, 624, 625, 626, 65535, 0x123456, 0xFFFFFFFF):
            pair.call("le_set_window", 0x1E19740, radio, 50, duration)
            pair.call("le_set_widening", 0x1E19822, radio, duration)
            pair.call("le_set_interval", 0x1E19848, slot, duration)
            require(pair.factory.read(radio+88, "H") == (0,), "Changing the interval resets events")
            pair.call("le_set_instant", 0x1E19722, slot, duration)
        for mode in range(8):
            pair.call("le_set_mode", 0x1E197FE, slot, mode, mode & 1, mode * 27)
        for offset in (-32768, -200, -1, 0, 1, 200, 32767):
            for cpu in pair.both:
                cpu.write(0x493C+16, "h", offset)
            pair.call("le_update_compensation", 0x1E1A09C, slot)
        for bank in (0, 1, 2):
            pair.call("le_prepare_rx", 0x1E1A380, radio, RX_POOL+48+bank*300, bank)
        pair.call("le_clear_timeout", 0x1E19840, slot)
        pair.call("le_adv_timeout", 0x1E1A31A, slot)
    return pair.results()


class RadioExchange(LePort):
    # Follow the slot owner, both DMA pools and their selectors across
    # command handling and interrupt delivery, including slot replacement.
    ordered_windows = ((LAYER, 556), *DMA, (EXCHANGE+0x2140, 4), (POWER, 372))


def list_entries(cpu, head):
    """Follow the two links that start each BR23 list entry."""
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

    def bind_messages(self):
        # A one-shot timer can disappear before the controller runs.
        # Follow the queued copy of its callback through the ring.
        for mailbox in list_entries(self.factory, 0x11694):
            queue = mailbox+12
            head, end, _, last = self.factory.read(queue, "4I")
            count, capacity, width = self.factory.read(queue+56, "3I")
            require(width == 4 and end == head+4*capacity and count <= capacity,
                    "Controller mailbox bounds")
            cursor = last-head+4
            while count:
                header, = self.factory.read(head + cursor % (end-head), "I")
                size = (header & 255)+1
                require(size <= count, "Controller message length")
                if header >> 28 == 3 and size == 4:
                    field = head + (cursor+4) % (end-head)
                    callback, = self.factory.read(field, "I")
                    if callback in self.timer_callbacks:
                        self.bind_heap_pointer(field, callback, self.timer_callbacks[callback])
                count -= size
                cursor += size*4

    def bind_heap_pointer(self, field, original, symbol):
        # The same object can occur in a connection window and the MMU
        # backing pages. Keep the binding for the bytes left after free.
        physical = self.factory.physical(field)
        require(self.rebuilt.physical(field) == physical, "Radio allocation mapping")
        self.bind_pointer(physical, original, symbol)
        if physical != field:
            self.bind_pointer(field, original, symbol)

    def check(self, name):
        if name == "controller_launch":
            bind_controller_entry(self)
        if self.relocated:
            if self.timer_callbacks:
                from timers import bind_timers
                bind_timers(self, callbacks=self.timer_callbacks,
                            owners={0x1E1645E: "controller_name"})
            for client in list_entries(self.factory, POWER):
                # Clients use the same registry. The context at +8 selects
                # either the Classic baseband or an individual LE slot.
                context, = self.factory.read(client+8, "I")
                if context == 0x11328+80:
                    self.bind_heap_pointer(client+12, 0x1E217A0, "classic_power_ops")
                elif context in (SLOTS, SLOTS+28):
                    self.bind_heap_pointer(client+12, 0x1E1850C, "le_power_ops")
        super().check(name)


def radio_pair(elf, app, model=LePort, *, pair_type=RadioPair):
    windows = (*DMA, *POOL_WINDOWS, (POWER, 372), (0x11320, 4), (0x493C, 1028), (0x4FB8, 12),
               (0x117A8, 8), (0x28000, 0x3F00), (0x2CC00, 0x3380))
    pair = pair_type(elf, app, windows, model)
    check_transport(pair)
    bind_workers(pair)
    pair.bind_pointer(LAYER+20, 0x1E148E7, "le_worker_name")
    pair.bind_pointer(LAYER+24, 0x1E1B290, "le_process")
    pair.bind_pointer(RADIOS+476, 0x1E1A8F0, "advertiser_callbacks")
    pair.bind_pointer(RADIOS+476, 0x1E1A898, "le_link_callbacks")
    for slot in (0x11394, 0x11424):
        pair.bind_pointer(slot+140, 0x1E1E152, "lmp_slave")
        pair.bind_pointer(slot+140, 0x1E1EAE0, "lmp_master")
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(POWER, "II", POWER, POWER)
        for offset in (-28, -20, -16, -12, -8, -4, LE_ENABLE):
            cpu.regs[offset] = 0x1234FEFE
    return pair


def slot_pair(elf, app, model=LePort, *, pair_type=RadioPair):
    pair = radio_pair(elf, app, model, pair_type=pair_type)
    pair.call("le_radio_start", 0x1E1A6E6, budget=20000)
    for cpu in pair.both:
        handlers = 0x1E1927A, 0x1E18916
        if cpu is pair.rebuilt and Path(elf).name == "application.elf":
            handlers = cpu.symbols["le_rx_irq"], cpu.symbols["le_event_irq"]
        require(cpu.read(VECTORS+38*4, "II") == handlers, "LE vectors")
        require((cpu.regs[LE_BASE], cpu.regs[LE_END]) == (EXCHANGE, EXCHANGE+0x2140),
                "LE exchange memory bounds")
    return pair


def check_dma_capacity(pair):
    # Fill both pools at once. Each unrounded packet budget is one byte
    # short of a word, so the final allocation must use a shorter payload.
    packets = []
    for name, entry, base, stride, count, full, last in (
            ("le_rx_alloc", 0x1E18CAE, RX_POOL, 308, 7, 255, 248),
            ("le_tx_alloc", 0x1E19F20, TX_POOL, 296, 15, 251, 236)):
        def allocate(size):
            return pair.call(name, entry, size, result=True)

        for index in range(count):
            data = allocate(full)
            require(data == base+40+index*stride, "Full-size LE packet stride")
            packets.append(data)
        require(not allocate(full) and not allocate(last+1), "LE packet capacity")
        data = allocate(last)
        require(data == base+40+count*stride, "LE packet tail")
        packets.append(data)
        require(not allocate(0), "Exhausted LE packet pool")

    for data in reversed(packets):
        pair.call("le_dma_release", 0x1E0E596, data)
    for base, capacity in ((RX_POOL, 2456), (TX_POOL, 4720)):
        require(pair.factory.read(base+28, "H") == (capacity,), "LE pool fully coalesced")


def compare_slots(elf, app):
    pair = slot_pair(elf, app)
    check_dma_capacity(pair)
    for power, state, substate in ((0, 1, 1), (4, 3, 1), (9, 1, 0), (15, 6, 1), (4, 3, 2)):
        for cpu in pair.both:
            cpu.write(0x493C, "H", power << 12)
            cpu.write(0x493C+16, "h", 200 - 25*power)
        first, second = (pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
                         for _ in range(2))
        require((first, second) == (SLOTS, SLOTS+28), "Both radio slots allocated")
        level = min(power, 9)
        settings = 0xF003C2 | (((1 << (level+1)) - 1) << 10)
        correction = int(((25*power - 200) << 20) / 24000)
        read = pair.factory.read
        for radio in (RADIOS, RADIOS+596):
            require(read(radio+8, "HHH") == (0x228, 0xBED6, 0x8E89), "Advertising access")
            require(read(radio+14, "8H") == (0, 0, 1, 1, 0, 0, 1, 1), "Initial bank state")
            require(read(radio+68, "HH") == (0x5555, 0x55), "Advertising CRC seed")
            require(read(radio+92, "4H") == (0x8295, 26, 282, 6), "Slot priorities and spacing")
            require(read(radio+288, "I")[0] == 0x7022D9 and
                    read(radio+296, "I")[0] == settings, "LE transmit power table")
            require(read(radio+304, "i")[0] == correction, "LE oscillator correction")
            require(read(radio+463, "B")[0] == level, "Clamp the power index")
            for head in (radio+392, radio+400, radio+408):
                require(read(head, "II") == (head, head), "Initialize a circular packet queue")
        for bank in range(2):
            for tx, offset in ((0, 376), (1, 384)):
                packet = pair.call("le_dma_alloc", 0x1E0E4D2, tx, 48, result=True)
                for cpu in pair.both:
                    cpu.write(RADIOS+offset+4*bank, "I", packet)
        for offset in (392, 400, 408):
            for _ in range(3):
                packet = pair.call("le_dma_alloc", 0x1E0E4D2, int(offset != 392), 60, result=True)
                pair.call("le_queue_push", 0x1E0E598, RADIOS+offset, packet)
        request = pair.call("le_allocate", 0x1E0E602, 24, result=True)
        for cpu in pair.both:
            cpu.write(first+20, "I", request)
            cpu.write(request, "II", PAYLOAD, PAYLOAD)
            cpu.write(PAYLOAD, "II", request, request)
            cpu.write(RADIOS+596+338, "BB", state, substate)
        pair.call("le_slot_close", 0x1E19FE8, first, budget=20000)
        require(pair.factory.read(PAYLOAD, "II") == (PAYLOAD, PAYLOAD), "Power request released")
        resumed = 2 if state in (1, 3) and substate == 1 else substate
        require(pair.factory.read(RADIOS+596+339, "B") == (resumed,), "Resume suspended slot")
        pair.call("le_slot_close", 0x1E19FE8, second, budget=20000)
        require(pair.factory.read(0x11320, "B") == (0,), "LE active slot count")
    counts, coverage = pair.results()
    # There are two hardware slots and two radio descriptors. A third
    # request must not displace either active connection.
    for name, entry in (("le_slot_alloc", 0x1E1A0C4), ("le_radio_alloc", 0x1E1A108)):
        pair = slot_pair(elf, app)
        for index in range(2):
            slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
            require(slot == SLOTS + index*28, "Fill the two hardware slots")
        before = pair.factory.load(EXCHANGE, 1272)
        expect_le_assert(pair, name, entry)
        require(pair.factory.load(EXCHANGE, 1272) == before, "Existing LE descriptors preserved")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)

    pair = slot_pair(elf, app)
    for offset in (0, 0xfffe):
        actual = pair.call("le_offset", 0x1E1855A, EXCHANGE+offset, result=True)
        require(actual == offset, "Representable LE DMA offset")
    expect_le_assert(pair, "le_offset", 0x1E1855A, EXCHANGE+0xffff)
    extra, visited = pair.results()
    return counts + extra, coverage | visited


class ConnectionSetup(RadioExchange):
    ordered_windows = (*RadioExchange.ordered_windows, (PAYLOAD, 64))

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
        options, = self.read(RADIOS+8, "H")
        if not self.option_trace or self.option_trace[-1] != options:
            self.option_trace.append(options)
        return ran

    def read_parameter(self, data, offset, *_):
        # Rebind the slot at the last parameter read. The PHY anchor is
        # taken from the slot again, while the frame belongs to radio 0.
        if data == PAYLOAD+4:
            self.write(SLOTS, "I", RADIOS+596)
        return self.read(data+offset, "H")[0]

    def set_instant(self, slot, instant, *_):
        require((slot, instant) == (SLOTS, 0), "Initial connection instant")
        require(self.read(RADIOS+349, "B") == (0x5a,), "Instant cleared before hardware update")
        require(self.read(RADIOS+596, "H") == (0x1204,), "PHY anchor after slot change")
        # The frame already owns its access address and CRC. The later
        # window, period and channel reads use the live LLData record.
        require(self.load(RADIOS+10, 4) == b"ABCD" and self.load(RADIOS+68, 4) == b"abc\0",
                "Connection identifiers published before setting the instant")
        if self.replace_parameters:
            self.write(PAYLOAD, "4s3sBHHHH5sBHH", b"WXYZ", b"xyz", 2, 3, 31, 0, 400,
                       bytes([1, 8, 0, 0, 16]), 0x69, 1000, 125)
        self.write(slot, "I", RADIOS)
        self.write(RADIOS+338, "B", 1)


def check_connection_setup(pair, *, replace_parameters=False):
    for cpu in pair.both:
        cpu.write(PAYLOAD, "4s3sBHHHH5sBHH", b"ABCD", b"abc", 1, 0, 32, 0, 200,
                  b"\xff"*5, 0xE5, 1000, 125)
        cpu.write(SLOTS+14, "B", 0)
        cpu.write(RADIOS+8, "H", 0x200)
        cpu.write(RADIOS+338, "B", 3)
        cpu.write(RADIOS+349, "B", 0x5a)
        cpu.write(RADIOS+596, "H", 0x1200)
        cpu.anchors[0, 0] = 0
        cpu.anchors[0, 14] = 0
        cpu.regs[44] = 123
        cpu.hook(cpu.symbols.get("bt_read16", 0x1E0E5F4), cpu.read_parameter)
        cpu.hook(cpu.symbols.get("le_set_instant", 0x1E19722), cpu.set_instant)
        cpu.option_trace = []
        cpu.replace_parameters = replace_parameters
    pair.call("le_control", 0x1E19960, SLOTS, 6, PAYLOAD, budget=10000)
    for cpu in pair.both:
        require(cpu.option_trace == [0x200, 0x204, 4, 0xC04, 0x1C04], "Frame option write order")
        require(cpu.read(RADIOS+338, "B") == (7,), "Peripheral transition after instant update")
        require(cpu.read(RADIOS+349, "B") == (0,), "Instant validity after hardware update")
        require(cpu.load(RADIOS+10, 4) == b"ABCD" and cpu.load(RADIOS+68, 4) == b"abc\0",
                "Original connection identifiers after the instant")
        if replace_parameters:
            require(cpu.read(RADIOS+46, "3H") == (0x801, 0, 0x70)
                    and cpu.load(RADIOS+144, 3) == bytes([0, 11, 36]), "Late channel map")
            require(tuple(cpu.anchors[0, i] for i in (1, 4, 6)) == (62, 0x8005, 0x8909),
                    "Late interval, window offset and hop")
        cpu.option_trace = None


def compare_control(elf, app):
    pair = slot_pair(elf, app, ConnectionSetup)
    pair.windows += ((0x4EAC, 4), (PAYLOAD, 64))
    rng = random.Random(0x1E19960)
    for index in range(2):
        slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        radio = RADIOS+596*index

        def control(command, *args):
            try:
                pair.call("le_control", 0x1E19960, slot, command, *args, budget=10000)
            except AssertionError as exc:
                raise AssertionError(f"Slot {index} command {command}, {args}: {exc}") from exc

        content = rng.randbytes(64)
        for cpu in pair.both:
            cpu.store(PAYLOAD, content)
            cpu.write(radio+18, "HH", 0x1000, 0x1100)
            cpu.store(radio+416, bytes(range(12)))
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
                cpu.write(radio+392, "I", PAYLOAD if valid else radio+392)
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
                            cpu.write(slot+14, "B", latency != 0)
                            cpu.write(radio+338, "B", mode)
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
                cpu.write(PAYLOAD+8, "HH", offset, 32)
                cpu.write(PAYLOAD+21, "B", 0xE5)
                cpu.anchors[index, 0] = 2046
                cpu.anchors[index, 14] = 0
                cpu.anchors[index, 3] = 8
                cpu.anchors[index, 4] = 0xF234
                cpu.anchors[index, 6] = 0
                cpu.regs[44] = 101
            pair.call("le_schedule_wrap", 0x1E19890, clock, bits, slot, PAYLOAD)
            anchor = pair.factory.anchors
            require(anchor[index, 0] == expected and anchor[index, 14] == 0x8000 | (expected >> 16),
                    "Connection anchor after advertising clock rollover")
            require(anchor[index, 4] == 0x7234 and anchor[index, 3] == (1 if skip else 8)
                    and anchor[index, 6] == (0x850A if skip else 0), "Skip first window")
    check_connection_setup(pair)
    check_connection_setup(pair, replace_parameters=True)
    return pair.results()


def compare_sleep_clock(elf, app):
    pair = slot_pair(elf, app)
    rc = 0x7310 + 540
    for source, enabled in ((0, 0), (1, 1), (0, 1)):
        for hz, shift in ((32000, 0), (31250, 1), (32768, 3)):
            nominal = (32 << shift) * 480000000 // hz
            for error in (-481, 0, 239, 480):
                for usec in (0, 624, 625, 12499, 12500, 12501, 62500, 500000, 0xFFFFFFFE):
                    phase = (usec + error) & 0x7FF
                    for cpu in pair.both:
                        cpu.write(POWER+60, "B", source)
                        cpu.write(rc, "B3xB7xII", enabled, shift, nominal+error, hz)
                        cpu.regs[PHASE] = phase
                    elapsed = pair.call("radio_elapsed", 0x1E1694C, usec, result=True)
                    if source or not enabled:
                        require(elapsed == (usec + phase//12) & 0xFFFFFFFF, "Untrimmed phase")
    for i in range(2):
        slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        client = pair.call("radio_power_register", 0x1E0EB1E, slot, PAYLOAD, result=True)
        require(pair.factory.read(client+8, "II") == (slot, PAYLOAD), "Sleep client binding")
        require(pair.factory.read(POWER+4, "I") == (client,), "Client order")
        for cpu in pair.both:
            cpu.write(slot+20, "I", client)
    for slot in (SLOTS, SLOTS+28):
        pair.call("le_slot_close", 0x1E19FE8, slot, budget=20000)
    require(pair.factory.read(POWER, "II") == (POWER, POWER), "Power list after slot close")
    return pair.results()


if __name__ == "__main__":
    import sys
    from machine import reference

    calls, _ = compare_control(sys.argv[1], reference(sys.argv[2]))
    print(f"LE radio control matched {sum(calls.values())} calls")
