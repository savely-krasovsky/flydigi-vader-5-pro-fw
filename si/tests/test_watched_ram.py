"""Record the accesses of synthetic PI32v2 loads, stores and ROM calls."""

from pi32v2_emu.encoding import enc

from machine import DATA, DATA_SIZE, FLASH, Machine
from pointers import ALIAS
from watched_ram import WatchedCore


class RomBuffers(Machine):
    watched = ((64, 4), (72, 4), (88, 4))


def test_rom_buffer_boundaries():
    model = RomBuffers(app=bytes(DATA - FLASH + DATA_SIZE))
    model.store(60, bytes(range(16)))
    model.store(84, bytes(range(16)))
    model.copy(ALIAS + 66, 86, 10, 0)
    model.fill(73, 0x1a5, 4, 0)
    assert model.compare(ALIAS + 64, 72, 2, 0) == 4 - 8
    model.copy(64, 72, 0, 0)
    assert model.watch.take() == [
        ("memcpy source", 88, 4, bytes(range(4, 8))),
        ("memcpy destination", 66, 2, bytes((2, 3))),
        ("memcpy destination", 72, 4, bytes(range(8, 12))),
        ("memset", 73, 3, bytes((0xa5,)) * 3),
        ("memcmp left", 64, 2, bytes((4, 5))),
        ("memcmp right", 72, 2, bytes((8, 0xa5))),
    ]


def test_host_access_and_alias():
    cpu = WatchedCore(((64, 4), (72, 4)))
    cpu.poke(60, bytes(range(20)))
    cpu.poke(ALIAS + 66, b"abcdefghi")
    expected = bytes(range(6)) + b"abcdefghi" + bytes(range(15, 20))
    assert cpu.peek(60, 20) == expected
    assert cpu.peek(ALIAS + 60, 20) == expected
    assert cpu.take() == []


def test_instructions_and_io():
    cpu = WatchedCore(((64, 4),))
    io = []
    cpu.set_mmio(lambda *args: io.append(args) or 13)
    cpu.poke(0, enc("st.b", b=1, d=0) + enc("ld.w", b=3, d=2) + enc("ld.w", b=4, d=5))
    cpu.set_reg(0, 0x1234)
    cpu.set_reg(1, ALIAS + 65)
    cpu.set_reg(3, 64)
    cpu.set_reg(4, 0x100000)
    assert cpu.run(3) == 3
    assert (cpu.r[2], cpu.r[5]) == (0x3400, 13)
    assert io == [(0x100000, 4, False, None)]
    assert cpu.take() == [("write", 65, 1, 0x34), ("read", 64, 4, 0x3400)]
