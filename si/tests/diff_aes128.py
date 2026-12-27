"""Check the host's software AES-128 with public and synthetic blocks."""

from random import Random

from diff_kernel import KernelPair
from machine import Machine, require

KEY, BLOCK, OUTPUT, CONTEXT = 0x18000, 0x18020, 0x18040, 0x18060


class BlockMemory(Machine):
    transfers = None

    def copy(self, dst, src, size, unused):
        if self.transfers is not None:
            self.transfers.append(("copy", dst, src, size))
        return super().copy(dst, src, size, unused)

    def fill(self, dst, value, size, unused):
        if self.transfers is not None:
            self.transfers.append(("fill", dst, value, size))
        return super().fill(dst, value, size, unused)

    def check_transfers(self, output):
        # One input copy, ten ShiftRows and nine MixColumns copies,
        # then save the result and clear the working state.
        require(len(self.transfers) == 22, "AES ROM transfer count")
        state = self.transfers[0][1]
        scratch = self.transfers[1][2]
        require(abs(scratch - state) >= 16, "Distinct AES work buffers")
        expected = [("copy", state, BLOCK, 16)]
        expected.extend([("copy", state, scratch, 16)] * 19)
        expected.extend([("copy", output, state, 16), ("fill", state, 0, 16)])
        require(self.transfers == expected, "AES block transfer order")
        self.transfers = None


def compare(elf, app):
    pair = KernelPair(elf, app, ((KEY, 288),), BlockMemory)
    rng = Random(0x1E0FC94)
    for context, key in ((0, KEY), (CONTEXT, 0)):
        require(not pair.call("aes128_init", 0x1E0FC94, context, key, result=True), "Missing key")
    for output, block, context in ((0, BLOCK, CONTEXT), (OUTPUT, 0, CONTEXT), (OUTPUT, BLOCK, 0)):
        require(not pair.call("aes128_encrypt", 0x1E0FE40, output, block, context, result=True),
                "Missing block argument")
    for i in range(33):
        key = rng.randbytes(16) if i else bytes(range(16))
        block = rng.randbytes(16) if i else bytes(range(0, 256, 17))
        for cpu in pair.both:
            cpu.store(KEY, key)
            cpu.store(BLOCK, block)
        require(pair.call("aes128_init", 0x1E0FC94, CONTEXT, KEY, result=True), "Key schedule")
        for output in (OUTPUT, BLOCK):
            for cpu in pair.both:
                cpu.transfers = []
            require(pair.call("aes128_encrypt", 0x1E0FE40, output, BLOCK, CONTEXT,
                              result=True, budget=30000), "Encrypt block")
            for cpu in pair.both:
                cpu.check_transfers(output)
            require(pair.factory.load(OUTPUT, 16) == pair.factory.load(output, 16), "In-place")
        if not i:
            require(pair.factory.load(OUTPUT, 16) == bytes.fromhex("69c4e0d86a7b0430d8cdb78070b4c55a"),
                    "FIPS 197, AES-128 example")
    return pair.results()
