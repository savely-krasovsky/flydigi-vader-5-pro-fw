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
