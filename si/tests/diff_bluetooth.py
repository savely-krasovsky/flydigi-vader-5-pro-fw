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


def compare_pairing(elf, app):
    import random
    from machine import require

    # Two SspPeer values, DHKey, random, capabilities and a guarded output.
    first, second, secret = DATA, DATA + 46, DATA + 92
    challenge, io, output = DATA + 116, DATA + 132, DATA + 144
    pair = KernelPair(elf, app, ((DATA - 8, 304),))
    rng = random.Random(0x1E2DED4)
    for n in (0, 1, 3, 55, 56, 63, 64, 65, 119, 120, 128, 256):
        content = rng.randbytes(n)
        for machine in pair.both:
            machine.store(DATA, content)
        pair.call("sha256Compute", 0x1E2D2F0, DATA, n, DATA + 256, result=True, budget=50000)

    # Call the public adapters in the rebuilt image and the corresponding
    # library functions directly in the reference. Only g returns a value.
    for z in (0, 0x80, 0x81, 255):
        for _ in range(4):
            content = rng.randbytes(256)
            for machine in pair.both:
                machine.store(DATA, content)
                machine.write(io + 3, "B", z)
            for name, pc, args, library in (
                    ("ssp_confirm", 0x1E2DED4, (first, second, z, output),
                     (first, second, first+24, io+3, output)),
                    ("ssp_compare", 0x1E2DF68, (first, second),
                     (first, second, first+24, second+24)),
                    ("ssp_check", 0x1E2E036, (first, second, secret, challenge, io, output),
                     (secret, first+24, second+24, challenge, io, first+40, second+40, output)),
                    ("ssp_link_key", 0x1E2E14E, (first, second, secret, output),
                     (secret, first+24, second+24, first+40, second+40, output))):
                left = pair.factory.call(pc, *library, budget=50000)
                right = pair.rebuilt.call(name, *args, budget=50000)
                if name == "ssp_compare":
                    require(left == right, "SSP comparison value")
                pair.check(name)
    return pair.results()


def compare_classic(elf, app):
    import random
    from kernel import seed_scheduler
    from machine import require

    pool = 0xB55C
    pair = KernelPair(elf, app, ((DATA, 256), (pool, 12288)))
    for machine in pair.both:
        seed_scheduler(machine)
    pair.call("bulk_start", 0x1E1F90C)

    # Keep the inputs separate and use synthetic values for both images.
    address, nonce, key = DATA, DATA + 16, DATA + 32
    offset, pin, output = DATA + 48, DATA + 64, DATA + 128
    rng = random.Random(0x1E21078)
    for _ in range(8):
        contents = rng.randbytes(256)
        for machine in pair.both:
            machine.store(DATA, contents)
        for name, pc, args in (
                ("classic_authenticate", 0x1E2159C, (address, nonce, key, output)),
                ("classic_initialization_key", 0x1E215AE, (pin, nonce, 16, address, output)),
                ("classic_combination_key", 0x1E2165C, (address, nonce, output)),
                ("classic_encryption_key", 0x1E214EA, (key, nonce, offset, 16, output))):
            pair.call(name, pc, *args, budget=150000)
            require(pair.factory.load(DATA, 128) == contents[:128] and
                    pair.factory.load(output+16, 112) == contents[144:], "Classic ABI guard")
        size = pair.call("buffer_largest", 0x1E2AF84, pool, result=True)
        require(size == 12216, "Leaked controller buffer")
    return pair.results()
