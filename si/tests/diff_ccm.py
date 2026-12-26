"""Exercise the BR23 CCM driver with deterministic peripheral responses."""

import random

from diff_kernel import KernelPair
from machine import Machine, require

PORT, DATA = 0x1E4300, 0x18000
PLAIN, CIPHER, RESULT = DATA+64, DATA+320, DATA+576


class Accelerator(Machine):
    """Record the DMA contract. No software cipher or device keys are needed."""

    def __init__(self, **options):
        super().__init__(**options)
        self.io = []
        self.regs = {0: 0}
        self.delay = 0
        self.key_wait = self.dma_wait = 0

    def mmio(self, address, width, write, value):
        offset = address - PORT
        require(width == 4 and 0 <= offset <= 64, f"Unexpected CCM access {address:#x}")
        if write:
            self.regs[offset] = value
            if offset == 0:
                if value & (1 << 30):
                    self.regs[0] = 0
                elif value & 0x50000:
                    self.dma_wait = self.delay
                elif value & 0x10:
                    self.regs[0] &= ~32
                    self.key_wait = self.delay
        else:
            value = self.regs[offset]
            if offset == 0:
                if value & 0x50000:
                    if self.dma_wait:
                        self.dma_wait -= 1
                    else:
                        value |= 1 << 31
                elif self.key_wait:
                    self.key_wait -= 1
                    value |= 32
        self.io.append((offset, write, value))
        return value


def compare(elf, app):
    pair = KernelPair(elf, app, ((DATA, 608),), Accelerator)
    rng = random.Random(0x1E4300)
    for receive in (0, 1):
        for header in (0, 1):
            for length in (0, 1, 16, 27, 31, 251, 255):
                for delay in (0, 3):
                    data = rng.randbytes(608)
                    result = rng.randbytes(16)
                    for machine in pair.both:
                        machine.store(DATA, data)
                        machine.io.clear()
                        machine.delay = delay
                        for i in range(4):
                            machine.regs[52+i*4] = int.from_bytes(result[i*4:i*4+4], "big")
                    pair.call("ccm_transfer", 0x1E0EFD4, DATA+1, DATA+17, DATA+30, header,
                              PLAIN, length, CIPHER, RESULT, 4, receive)
                    a, b = pair.both
                    require(a.io == b.io, f"CCM register order {a.io} != {b.io}")
                    require(a.load(RESULT, 16) == result, "CCM result byte order")
                    addresses = (CIPHER, PLAIN) if receive else (PLAIN, CIPHER)
                    require((a.regs[36], a.regs[40]) == addresses, "DMA direction")
                    require(a.regs[44] == length and a.regs[48] == 4, "DMA lengths")
    return pair.results()


class BlockPort(Accelerator):
    def __init__(self, **options):
        super().__init__(**options)
        self.samples = []

    def mmio(self, address, width, write, value):
        if address == 0x1E3B00:
            require(width == 4 and not write, "Random sample")
            value = self.samples.pop()
            self.io.append((address, write, value))
            return value
        if address == PORT and write and value == 1:
            self.dma_wait = self.delay
        if address == PORT and not write and self.regs[0] == 1 and self.dma_wait:
            self.dma_wait -= 1
            self.io.append((0, False, 5))
            return 5
        return super().mmio(address, width, write, value)


def compare_block(elf, app):
    pair = KernelPair(elf, app, ((DATA, 128),), BlockPort)
    rng = random.Random(0x1E0E91C)
    for count in (0, 1, 8, 16, 31, 128):
        samples = [rng.getrandbits(32) for _ in range(count)]
        for cpu in pair.both:
            cpu.samples = samples.copy()
        pair.call("random_bytes", 0x1E0EAB2, DATA, count)
        require(pair.factory.io == pair.rebuilt.io and not pair.factory.samples, "RNG reads")
        require(pair.factory.load(DATA, count) == bytes(v & 255 for v in reversed(samples)),
                "RNG byte selection")
    for delay in (0, 1, 7):
        for offset in range(4):
            data = rng.randbytes(128)
            result = rng.randbytes(16)
            for cpu in pair.both:
                cpu.store(DATA, data)
                cpu.io.clear()
                cpu.delay = delay
                for i in range(4):
                    cpu.regs[12+4*i] = int.from_bytes(result[i*4:i*4+4], "little")
            pair.call("aes_encrypt_block", 0x1E0E91C, DATA+offset, DATA+offset+16, DATA+offset+32)
            require(pair.factory.io == pair.rebuilt.io, "Block register order")
            require(pair.factory.load(DATA+offset+32, 16) == result, "Block result")
            for port, begin in ((8, offset), (4, offset+16)):
                written = [v for reg, write, v in pair.factory.io if write and reg == port]
                expected = [int.from_bytes(data[i:i+4], "big") for i in range(begin+12, begin-1, -4)]
                require(written == expected, "Block input order")
    return pair.results()
