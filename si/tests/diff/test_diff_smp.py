"""Check LE legacy pairing with the Bluetooth Core c1 example and synthetic peers."""

from random import Random

from board import CONTROLLER, controller
from machine import require
from test_diff_kernel import KernelPair

SMP = controller("smp")
INPUT, OUTPUT = 0x18000, 0x18020


def little(text):
    return bytes.fromhex(text)[::-1]


def check_blocks(pair):
    # Packet payloads and stack temporaries can start at any byte.
    sample = bytes(range(64))
    for offset in range(4):
        first = INPUT+offset
        second = INPUT+20+offset
        out = INPUT+40+offset
        for cpu in pair.both:
            cpu.store(INPUT, sample)
        block = sample[offset:offset+16]
        pair.call("smp_copy_reversed", out, first)
        require(pair.factory.load(out, 16) == block[::-1], "Reverse into a separate block")
        pair.call("smp_reverse_block", out)
        require(pair.factory.load(out, 16) == block, "Reverse in place")
        expected = bytes(a ^ b for a, b in zip(block, sample[20+offset:36+offset]))
        for result in (out, first, second):
            for cpu in pair.both:
                cpu.store(INPUT, sample)
            pair.call("smp_xor_block", first, second, result)
            start = result-INPUT
            require(pair.factory.load(INPUT, 64) == sample[:start]+expected+sample[start+16:],
                    "XOR permits an input as the destination")


def test_smp(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (INPUT, 64)))
    check_blocks(pair)
    rng = Random(0x1E0FFE4)
    for i in range(18):
        state, block = rng.randbytes(5924), rng.randbytes(16)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.store(INPUT, block)
            if not i:
                cpu.store(SMP, little("a1a2a3a4a5a6"))
                cpu.store(controller("le_address"), little("b1b2b3b4b5b6"))
                cpu.store(controller("smp.request"),
                          little("07071000000101") + little("05000800000302"))
                cpu.store(controller("smp.temporary_key"), bytes(16))
                cpu.store(INPUT, little("5783d52156ad6f0e6388274ec6702ee0"))
        pair.call("smp_encrypt", INPUT, OUTPUT, result=True, budget=30000)
        result = pair.call("smp_confirm", INPUT, (i+1) & 1, OUTPUT,
                           result=True, budget=60000)
        require(result == 0, "Confirm value computed")
        if not i:
            require(pair.factory.load(OUTPUT, 16) == little("1e1e3fef878988ead2a74dc5bef13b86"),
                    "Bluetooth Core, Vol 3, Part H, c1 example")
    return pair.results()
