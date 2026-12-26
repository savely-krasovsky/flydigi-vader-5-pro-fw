"""Compare the ABI between the controller and the Bluetooth library."""

from diff_kernel import KernelPair

DATA = 0x18000


def compare(elf, app):
    pair = KernelPair(elf, app, ((DATA, 1030),))
    for length in (*range(65), 127, 128, 255, 256, 257, 1024):
        for machine in pair.both:
            machine.store(DATA, bytes(range(256))*4 + bytes(6))
        pair.call("endian_change", 0x1E1CE2A, DATA + 3, length, budget=15000)
    return pair.results()
