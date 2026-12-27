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


def compare_format(elf, app):
    import random
    from machine import require

    descriptor, args, source, output = DATA, DATA + 64, DATA + 512, DATA + 1537
    pair = KernelPair(elf, app, ((DATA, 3072),))
    rng = random.Random(0x1E0E71E)
    pair.call("packet_size", 0x1E0E63E, 0, args, result=True)
    for fmt, words in (
            ("", ()), ("?1!H", (0xFF, 0x12345)), ("1A1", (1, source, 3)),
            ("1Hc05", (3, 0xBEEF, source)), ("12A", (1, 2, source)),
            ("1C248", (0, source)), ("1b03", (1, 2, 3, 4)),
            ("L1B", (17, 0xE0, source)), ("lHB", (9, 0x1234, source+8)),
            ("Lb00B", (21, source)), ("lB2LB", (6, source, 5, 8, source+32))):
        for machine in pair.both:
            machine.store(descriptor, fmt.encode() + b"\0")
            machine.store(source, bytes(range(256)))
            if words:
                machine.write(args, "I" * len(words), *words)
        predicted = pair.call("packet_size", 0x1E0E63E, descriptor, args, result=True)
        written = pair.call("packet_encode", 0x1E0E71E, output, descriptor, args, result=True)
        if "b" not in fmt:
            require(written == predicted, fmt)

    for n in (0, 1, 2, 6, 8, 12, 16, 23, 31, 64, 99, 127, 248, 255, 256, 999):
        fields = [("C%03d" % n, [source]), ("LB", [n, source]), ("lB", [n, source])]
        if n < 100:
            fields += [("b%02d" % n, [rng.getrandbits(32) for _ in range(n)]),
                       ("c%02d" % n, [source])]
        for token, words in fields:
            words.extend(rng.getrandbits(32) for _ in range(5))
            initial = rng.randbytes(3072)
            for machine in pair.both:
                machine.store(DATA, initial)
                machine.store(descriptor, (token + "1234H").encode() + b"\0")
                machine.write(args, "I" * len(words), *words)
            size = pair.call("packet_size", 0x1E0E63E, descriptor, args, result=True)
            written = pair.call("packet_encode", 0x1E0E71E, output, descriptor, args, result=True)
            require(written == size == n + 12 + (token == "lB"), token)
    return pair.results()


def compare_bytes(elf, app):
    from machine import require

    pair = KernelPair(elf, app, ((DATA, 1024), (0x6EC0, 32)))
    data = bytes(range(256))*2
    for machine in pair.both:
        machine.store(DATA, data)
    for i in range(256):
        pair.call("bt_read16", 0x1E0E5F4, DATA, i, result=True)
        pair.call("bt_read32", 0x1E0EECE, DATA, i, result=True)
        pair.call("bt_hex_digit", 0x1E0EAD2, i, result=True)
        pair.call("bt_format_address", 0x1E0EAEE, DATA+i)
        text = "".join(f"{x:02X}:" for x in data[i:i+6][::-1]).encode()
        require(pair.factory.load(0x6EC4, 18) == text, "Diagnostic address")
    for n in (0, 1, 2, 6, 8, 16, 32, 127, 255, 256):
        for offset in (512, 0, 1):
            pair.call("bt_reverse", 0x1E0EA52, DATA, DATA+offset, n)
    return pair.results()


def compare_words(elf, app):
    from diff_discovery import DiscoveryPort, RANDOM
    from machine import require

    pair = KernelPair(elf, app, ((DATA-1, 260),), model=DiscoveryPort)
    samples = bytes(range(256))
    guard = b"\xcd"*260
    for length in range(256):
        start = 1 + length % 4
        for cpu in pair.both:
            cpu.store(DATA-1, guard)
            cpu.accesses.clear()
            cpu.regs[RANDOM] = int.from_bytes(samples[:4], "little")

            def pause(ticks, *_, cpu=cpu):
                reads = len(cpu.accesses)
                require(ticks == 10 and reads == len(cpu.events)+1, "Delay after each word")
                end = min(4*reads, length)
                require(cpu.load(DATA-1+start, end) == samples[:end], "Word copied before delay")
                cpu.events.append(ticks)
                cpu.regs[RANDOM] = int.from_bytes(samples[4*reads:4*reads+4], "little")

            cpu.hook(cpu.symbols.get("delay", 0x1E0E224), pause)
        pair.call("random_fill_words", 0x1E1CABC, DATA-1+start, length, budget=12000)
        for cpu in pair.both:
            require(len(cpu.accesses) == len(cpu.events) == (length+3)//4, "Word count")
            expected = guard[:start] + samples[:length] + guard[start+length:]
            require(cpu.load(DATA-1, 260) == expected, "Word output and tail guards")
    return pair.results()


def compare_curve(elf, app):
    from diff_discovery import DiscoveryPort, RANDOM
    from machine import require

    class PairingPort(DiscoveryPort):
        def mmio(self, address, width, write, value):
            if address == RANDOM:
                require(len(self.accesses) < len(self.samples), "Extra pairing register read")
                self.regs[RANDOM] = self.samples[len(self.accesses)]
            return super().mmio(address, width, write, value)

    # Loop the public value back on each CPU independently. No fixture
    # contains a key, and neither CPU supplies input to the other.
    key, secret = DATA, DATA + 64
    pair = KernelPair(elf, app, ((DATA-8, 104),), model=PairingPort)
    for cpu in pair.both:
        cpu.samples = ()
        cpu.store(DATA-8, bytes([0xCD])*104)
    pair.call("ssp_public_key", 0x1E2DDF0, key, budget=20000000)
    for cpu in pair.both:
        require(not cpu.accesses, "Unexpected register access during public key generation")
    for samples in ((0x55,)*24, tuple(0x12345600 + i for i in range(1, 25))):
        for cpu in pair.both:
            cpu.samples = samples
            cpu.accesses.clear()
            cpu.store(secret, bytes([0xCD])*24)
        ok = pair.call("ssp_shared_secret", 0x1E2DD4E, key, secret, result=True, budget=20000000)
        require(ok == 1, "SSP key agreement")
        for cpu in pair.both:
            require(cpu.accesses == [(RANDOM, False, n) for n in samples], "SSP entropy requests")
            for start, size in ((key-8, 8), (key+48, 16), (secret+24, 8)):
                require(cpu.load(start, size) == bytes([0xCD])*size, "SSP buffer guard")
    return pair.results()
