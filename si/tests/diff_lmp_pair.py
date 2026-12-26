"""BR/EDR Secure Simple Pairing on an allocated ACL link."""

from itertools import product

from diff_discovery import DATA, RANDOM
from diff_kernel import KernelPair
from diff_lmp_legacy import RANDOM_WORD
from diff_lmp_release import connected
from diff_sniff import FIRST, pop
from machine import require

PAIR = 0x19100


def compare(elf, app):
    pair = KernelPair(elf, app, ((PAIR-4, 216),))
    for local, remote, flags, oob in product(range(5), range(5), range(4), range(4)):
        # The unsupported extended capability with no mutual OOB
        # information would enter the firmware's assertion loop.
        if flags and 4 in (local, remote) and not {2, 3}.intersection((local, remote)) and oob != 3:
            continue
        for cpu in pair.both:
            cpu.write(PAIR, "BBB", local, oob & 1, flags & 1)
            cpu.write(PAIR+108, "BBB", remote, oob >> 1, flags >> 1)
            cpu.write(PAIR+196, "BB", 0xff, 9)
        pair.call("lmp_select_protocol", 0x1E1DD84, PAIR)
        protocol, bit = pair.factory.read(PAIR+196, "BB")
        if not flags or 3 in (local, remote) or max(local, remote) < 2:
            require((protocol, bit) == (0, 0), "Confirmation")
        elif 2 in (local, remote):
            require((protocol, bit) == (2, 9), "Passkey entry")
        else:
            require((protocol, bit) == (1, 9), "Out of band")
    return pair.results()


def setup(elf, app):
    pair, link = connected(elf, app)
    pair.windows += ((PAIR-4, 216),)
    for cpu in pair.both:
        cpu.write(FIRST+136, "I", PAIR)
        cpu.regs[RANDOM] = RANDOM_WORD
    return pair, link


def compare_key(elf, app):
    pair, link = setup(elf, app)
    pair.call("lmp_prepare_public_key", 0x1E1DEC0, FIRST, budget=20000000)
    require(pair.factory.read(PAIR+192, "BBB") == (1, 1, 48), "Encapsulated header")
    for offset in (0, 16, 32):
        for cpu in pair.both:
            cpu.store(DATA, cpu.load(PAIR+4+offset, 16))
        pair.call("lmp_receive_public_key", 0x1E1CFAA, FIRST, DATA, budget=20000000)
        require(pop(pair, link) == bytes([6, 62]), "Accept public key fragment")
        require(pair.factory.read(PAIR+111, "B") == (offset+16,), "Received key length")
        require(any(pair.factory.load(PAIR+84, 24)) == (offset == 32), "Complete key")
    return pair.results()
