"""BR23 LE exchange RAM, indirect anchor registers and event masks."""

import random

from diff_kernel import KernelPair
from machine import Machine, require

EXCHANGE = 0xF1E0
SLOTS = EXCHANGE + 16
RADIOS = SLOTS + 56
PAYLOAD = 0x12000
PORT = 0x1C801C


class LePort(Machine):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs = dict.fromkeys((0, 4, 8, 12, 16, 20, 28, 48, 52), 0)
        self.anchors = {}
        self.accesses = []
        self.busy = 0

    def mmio(self, address, width, write, value):
        reg = address - PORT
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
            value = self.regs[reg]
            if reg == 28 and self.busy:
                self.busy -= 1
                value |= 2
        self.accesses.append((reg, write, value))
        return value


class LePair(KernelPair):
    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.accesses == b.accesses, f"{name} LE port: {a.accesses} != {b.accesses}")
        require(a.anchors == b.anchors, f"{name} anchor registers")
        for machine in self.both:
            machine.accesses.clear()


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
            for priority in (1, 31, 0, 7, 2):
                for cpu in pair.both:
                    cpu.write(radio+591, "B", held)
                pair.call("le_set_priority", 0x1E18624, radio, priority)
                pair.call("le_hold", 0x1E188C2, radio, priority)
        for index in range(2):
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
    from machine import RETURN

    # Execute the memory setup in le_start up to IRQ registration.
    image = pair.factory
    image.hook(0x1E1A73E, lambda *_: image.cpu.set_reg("rets", RETURN))
    image.cpu.set_reg(4, EXCHANGE)
    image.call(0x1E1A710, EXCHANGE)
    pair.rebuilt.call("le_dma_init")
    require(image.read(0x7310+420, "II") == (RX_POOL, TX_POOL), "LE DMA memory")
    pair.check("LE pool setup")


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
    return pair.results()
