"""Check the host's software AES-128 with public and synthetic blocks."""

from random import Random

from diff_kernel import KernelPair
from machine import require

KEY, BLOCK, OUTPUT, CONTEXT = 0x18000, 0x18020, 0x18040, 0x18060


def compare(elf, app):
    pair = KernelPair(elf, app, ((KEY, 288),))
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
            require(pair.call("aes128_encrypt", 0x1E0FE40, output, BLOCK, CONTEXT,
                              result=True, budget=30000), "Encrypt block")
            require(pair.factory.load(OUTPUT, 16) == pair.factory.load(output, 16), "In-place")
        if not i:
            require(pair.factory.load(OUTPUT, 16) == bytes.fromhex("69c4e0d86a7b0430d8cdb78070b4c55a"),
                    "FIPS 197, AES-128 example")
    return pair.results()
