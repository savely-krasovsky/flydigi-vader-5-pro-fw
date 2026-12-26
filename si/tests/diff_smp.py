"""Check LE legacy pairing with the Bluetooth Core c1 example and synthetic peers."""

from random import Random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import require

SMP = CONTROLLER + 5752
INPUT, OUTPUT = 0x18000, 0x18020


def little(text):
    return bytes.fromhex(text)[::-1]


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (INPUT, 64)))
    rng = Random(0x1E0FFE4)
    for i in range(18):
        state, block = rng.randbytes(5924), rng.randbytes(16)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.store(INPUT, block)
            if not i:
                cpu.store(SMP, little("a1a2a3a4a5a6"))
                cpu.store(CONTROLLER+632, little("b1b2b3b4b5b6"))
                cpu.store(SMP+30, little("07071000000101") + little("05000800000302"))
                cpu.store(SMP+58, bytes(16))
                cpu.store(INPUT, little("5783d52156ad6f0e6388274ec6702ee0"))
        pair.call("smp_encrypt", 0x1E0FFA4, INPUT, OUTPUT, result=True, budget=30000)
        result = pair.call("smp_confirm", 0x1E0FFE4, INPUT, (i+1) & 1, OUTPUT,
                           result=True, budget=60000)
        require(result == 0, "Confirm value computed")
        if not i:
            require(pair.factory.load(OUTPUT, 16) == little("1e1e3fef878988ead2a74dc5bef13b86"),
                    "Bluetooth Core, Vol 3, Part H, c1 example")
    return pair.results()
