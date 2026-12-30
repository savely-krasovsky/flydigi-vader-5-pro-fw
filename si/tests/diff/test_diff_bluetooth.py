"""Compare the ABI between the controller and the Bluetooth library."""

import random

from addresses import at, field, size
from kernel import seed_scheduler
from machine import Machine, require
from test_diff_discovery import RANDOM, DiscoveryPort
from test_diff_kernel import KernelPair

DATA = 0x18000


def test_bluetooth(elf, app):
    pair = KernelPair(elf, app, ((DATA, 1030),))
    for length in (*range(65), 127, 128, 255, 256, 257, 1024):
        for machine in pair.both:
            machine.store(DATA, bytes(range(256))*4 + bytes(6))
        pair.call("endian_change", DATA + 3, length, budget=15000)
    return pair.results()


def test_pairing(elf, app):
    # The key, nonce and address of each side, DHKey, random, capabilities and
    # a guarded output.
    first, second, secret = DATA, DATA + 46, DATA + 92
    nonce, address = 24, 40
    challenge, io, output = DATA + 116, DATA + 132, DATA + 144
    pair = KernelPair(elf, app, ((DATA - 8, 304),))
    rng = random.Random(0x1E2DED4)
    for n in (0, 1, 3, 55, 56, 63, 64, 65, 119, 120, 128, 256):
        content = rng.randbytes(n)
        for machine in pair.both:
            machine.store(DATA, content)
        pair.call("sha256Compute", DATA, n, DATA + 256, result=True, budget=50000)

    for z in (0, 0x80, 0x81, 255):
        for _ in range(4):
            content = rng.randbytes(256)
            for machine in pair.both:
                machine.store(DATA, content)
                machine.write(io + 3, "B", z)
            for name, args in (
                    ("f1_function", (first, second, first+nonce, io+3, output)),
                    ("g_function", (first, second, first+nonce, second+nonce)),
                    ("f3_function", (secret, first+nonce, second+nonce, challenge, io,
                                     first+address, second+address, output)),
                    ("f2_function", (secret, first+nonce, second+nonce, first+address,
                                     second+address, output))):
                pair.call(name, *args, result=name == "g_function", budget=50000)

    # RFC 4231, test case 6. The BR23 HMAC entry selects SHA-256 at
    # link time. A key larger than one block is hashed before use.
    key = b"\xaa" * 131
    message = b"Test Using Larger Than Block-Size Key - Hash Key First"
    digest = bytes.fromhex("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54")
    for cpu in pair.both:
        cpu.store(DATA, key)
        cpu.store(DATA + 144, message)
        cpu.store(DATA + 255, b"[" + bytes(32) + b"]")
    pair.call("hmacCompute", DATA, len(key), DATA + 144, len(message), DATA + 256,
              budget=100000)
    require(pair.factory.load(DATA + 255, 34) == b"[" + digest + b"]", "RFC 4231 case 6")
    return pair.results()


def test_classic(elf, app):
    pool = at("acl_rx_pool")
    pair = KernelPair(elf, app, ((DATA, 256), (pool, size("acl_rx_pool"))))
    for machine in pair.both:
        seed_scheduler(machine)
    pair.call("bulk_start")

    # Keep the inputs separate and use synthetic values for both images.
    address, nonce, key = DATA, DATA + 16, DATA + 32
    offset, pin, output = DATA + 48, DATA + 64, DATA + 128
    rng = random.Random(0x1E21078)
    for _ in range(8):
        contents = rng.randbytes(256)
        for machine in pair.both:
            machine.store(DATA, contents)
        for name, args in (
                ("function_E1", (address, nonce, key, output)),
                ("function_E22", (pin, nonce, 16, address, output)),
                ("function_E3", (key, nonce, offset, 16, output))):
            pair.call(name, *args, budget=150000)
            require(pair.factory.load(DATA, 128) == contents[:128] and
                    pair.factory.load(output+16, 112) == contents[144:], "Classic ABI guard")
        largest = pair.call("buffer_largest", pool, result=True)
        require(largest == 12216, "Leaked controller buffer")
    return pair.results()


def test_bigint(elf, app):
    # bi_initialize owns the first 72-byte block of the pool for the
    # radix until termination.
    ctx, pool, source = DATA, DATA+80, DATA+368
    counts = ctx + field("BI_CTX.active_count")

    words = size("bigint")  # The digits follow the header in the same block.

    class Pool(Machine):
        windows = ((DATA-4, 416),)

    pair = KernelPair(elf, app, Pool.windows, model=Pool)

    # LTO in the factory and Osize builds splits the first argument on
    # export. Ospeed keeps the original pointer to the complete integer.
    link_map = elf.with_suffix(".map").read_text()
    by_pointer = "/crypto_toolbox_Ospeed.a(bigint.o)" in link_map
    require(by_pointer != ("/crypto_toolbox_Osize.a(bigint.o)" in link_map),
            "Expected one BR23 toolbox in the link map")

    def read_number(value):
        # The linked importer always consumes sixteen big-endian bytes.
        for cpu in pair.both:
            cpu.store(source, value.to_bytes(16, "big"))
        return pair.call("bi_read_from_byte", ctx, source, result=True)

    pair.call("bi_initialize", ctx, pool)
    value = int.from_bytes(bytes(range(0x40, 0x50)), "big")
    for shift in (0, 1, 31, 33, 65, 97, 129):
        number = read_number(value)
        require(number == pool+72, "Reuse the second block")
        # Move four, three, two, one or no whole words in comp_right_shift.
        pair.call("bi_rshift", number, shift, result=True)
        expected = value >> shift
        count = max(1, (expected.bit_length()+31)//32)
        require(pair.factory.read(number + field("bigint.size"), "H") == (count,),
                "Shifted word count")
        require(pair.factory.load(number + words, 4*count) == expected.to_bytes(4*count, "little"),
                "Shifted word contents")

        if expected:
            # The compiler removes the unused context from bi_lshift.
            pair.call("bi_lshift", number, shift)
            count, = pair.factory.read(number + field("bigint.size"), "H")
            require(count == 4, "Restored word count")
            export = "bi_wirte_to_byte"
            split = count, number + words, source+16
            rebuilt = (number, source+16) if by_pointer else split
            pair.factory.call(export, *split)
            pair.rebuilt.call(export, *rebuilt)
            pair.check(export)
            require(pair.factory.load(source+16, 16) == (expected << shift).to_bytes(16, "big"),
                    "Export after dropping low bits")

        for cpu in pair.both:
            cpu.write(number + field("bigint.refs"), "I", 2)
        pair.call("bi_free", ctx, number)
        require(pair.factory.read(number + field("bigint.refs"), "I") == (1,) and
                pair.factory.read(counts, "II") == (2, 0), "Retain shared block")
        pair.call("bi_free", ctx, number)
        require(pair.factory.read(ctx + field("BI_CTX.free_list"), "I") == (number,) and
                pair.factory.read(counts, "II") == (1, 1), "Release final reference")

    # A bit at position i represents x^i. Check (x^3 + 1)(x^2 + x + 1)
    # modulo x^3 + x + 1, then (x + 1)^2 modulo x^2 + 1 for a zero result.
    for a, b, product, divisor, residue in ((9, 7, 63, 11, 5), (3, 3, 5, 5, 0)):
        number = read_number(a)
        pair.call("bi_poly_mul", ctx, number, read_number(b), result=True)
        require(pair.factory.read(number + words, "I") == (product,), "Binary polynomial product")
        pair.call("bi_poly_mod2", ctx, number, read_number(divisor), result=True)
        require(pair.factory.read(number + words, "I") == (residue,), "Binary polynomial remainder")
        pair.call("bi_free", ctx, number)
        require(pair.factory.read(counts, "II") == (1, 3), "Release operands and temporary")

    pair.call("bi_terminate", ctx)
    require(pair.factory.read(counts, "II") == (0, 4), "Return all four blocks")
    return pair.results()


def test_format(elf, app):
    descriptor, args, source, output = DATA, DATA + 64, DATA + 512, DATA + 1537
    pair = KernelPair(elf, app, ((DATA, 3072),))
    rng = random.Random(0x1E0E71E)
    pair.call("packet_size", 0, args, result=True)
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
        predicted = pair.call("packet_size", descriptor, args, result=True)
        written = pair.call("packet_encode", output, descriptor, args, result=True)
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
            predicted = pair.call("packet_size", descriptor, args, result=True)
            written = pair.call("packet_encode", output, descriptor, args, result=True)
            require(written == predicted == n + 12 + (token == "lB"), token)
    return pair.results()


def test_bytes(elf, app):
    pair = KernelPair(elf, app, ((DATA, 1024), (at("current_activity"), 4),
                                 (at("bt_address_text"), size("bt_address_text"))))
    data = bytes(range(256))*2
    for machine in pair.both:
        machine.store(DATA, data)
    for i in range(256):
        pair.call("bt_read16", DATA, i, result=True)
        pair.call("bt_read32", DATA, i, result=True)
        pair.call("bt_hex_digit", i, result=True)
        pair.call("bt_format_address", DATA+i)
        text = "".join(f"{x:02X}:" for x in data[i:i+6][::-1]).encode()
        require(pair.factory.load(at("bt_address_text"), 18) == text, "Diagnostic address")
    for n in (0, 1, 2, 6, 8, 16, 32, 127, 255, 256):
        for offset in (512, 0, 1):
            pair.call("bt_reverse", DATA, DATA+offset, n)
    return pair.results()


def test_words(elf, app):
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

            cpu.hook("delay", pause)
        pair.call("random_fill_words", DATA-1+start, length, budget=12000)
        for cpu in pair.both:
            require(len(cpu.accesses) == len(cpu.events) == (length+3)//4, "Word count")
            expected = guard[:start] + samples[:length] + guard[start+length:]
            require(cpu.load(DATA-1, 260) == expected, "Word output and tail guards")
    return pair.results()


def test_curve(elf, app):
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
    pair.call("ssp_public_key", key, budget=20000000)
    for cpu in pair.both:
        require(not cpu.accesses, "Unexpected register access during public key generation")
    for samples in ((0x55,)*24, tuple(0x12345600 + i for i in range(1, 25))):
        for cpu in pair.both:
            cpu.samples = samples
            cpu.accesses.clear()
            cpu.store(secret, bytes([0xCD])*24)
        ok = pair.call("ssp_shared_secret", key, secret, result=True, budget=20000000)
        require(ok == 1, "SSP key agreement")
        for cpu in pair.both:
            require(cpu.accesses == [(RANDOM, False, n) for n in samples], "SSP entropy requests")
            for start, length in ((key-8, 8), (key+48, 16), (secret+24, 8)):
                require(cpu.load(start, length) == bytes([0xCD])*length, "SSP buffer guard")
    return pair.results()
