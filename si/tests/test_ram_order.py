"""Exercise the optional RAM observer with synthetic PI32v2 loads and stores."""

from struct import pack
from unittest.mock import Mock

import pytest
from pi32v2_emu.encoding import enc

from machine import DATA, DATA_SIZE, FLASH, Machine
from memory import BASE, PAGE, TABLE, VALID, Stacks
from ram_order import ALIAS, OrderedCore, PointerBindings
from test_diff_kernel import KernelPair, LinkedAddress


class RomBuffers(Machine):
    ordered_windows = ((64, 4), (72, 4), (88, 4))


@pytest.fixture
def ordered(monkeypatch):
    """Observe the windows of every machine that this test builds."""
    monkeypatch.setenv("SI_RAM_ORDER", "1")


@pytest.mark.usefixtures("ordered")
def test_rom_buffer_boundaries():
    model = RomBuffers(app=bytes(DATA - FLASH + DATA_SIZE))
    model.store(60, bytes(range(16)))
    model.store(84, bytes(range(16)))
    model.copy(ALIAS + 66, 86, 10, 0)
    model.fill(73, 0x1a5, 4, 0)
    assert model.compare(ALIAS + 64, 72, 2, 0) == 4 - 8
    model.copy(64, 72, 0, 0)
    assert model.ram_order.take() == [
        ("memcpy source", 88, 4, bytes(range(4, 8))),
        ("memcpy destination", 66, 2, bytes((2, 3))),
        ("memcpy destination", 72, 4, bytes(range(8, 12))),
        ("memset", 73, 3, bytes((0xa5,)) * 3),
        ("memcmp left", 64, 2, bytes((4, 5))),
        ("memcmp right", 72, 2, bytes((8, 0xa5))),
    ]
    ram = model.ram_order
    assert (ram.reads, ram.writes, ram.transfers) == (0, 0, 6)


@pytest.mark.usefixtures("ordered")
def test_transient_rom_copy():
    a, b = (RomBuffers(app=bytes(DATA - FLASH + DATA_SIZE)) for _ in range(2))
    for model in (a, b):
        model.store(80, b"old" if model is a else b"odd")
        model.copy(64, 80, 3, 0)
        model.fill(64, 0, 3, 0)
    assert a.load(64, 4) == b.load(64, 4)
    with pytest.raises(AssertionError, match="copy RAM access 0 memcpy destination at 0x41"):
        a.ram_order.check(b.ram_order, "copy")


def test_host_access_and_alias():
    cpu = OrderedCore(((64, 4), (72, 4)))
    cpu.poke(60, bytes(range(20)))
    cpu.poke(ALIAS + 66, b"abcdefghi")
    expected = bytes(range(6)) + b"abcdefghi" + bytes(range(15, 20))
    assert cpu.peek(60, 20) == expected
    assert cpu.peek(ALIAS + 60, 20) == expected
    assert cpu.take() == []


def test_instructions_and_io():
    cpu = OrderedCore(((64, 4),))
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
    assert (cpu.reads, cpu.writes) == (1, 1)


@pytest.mark.usefixtures("ordered")
def test_mapped_page_boundaries():
    class Mapped(Stacks):
        ordered_windows = ((2 * PAGE - 4, 4), (4 * PAGE, 4))

    model = Mapped(app=bytes(DATA - FLASH + DATA_SIZE))
    cpu = model.cpu
    cpu.watch_pages(BASE, 3 * PAGE, model.spans)
    cpu.mmu(BASE, 3 * PAGE, TABLE, 7, VALID, VALID - 1)
    model.write(TABLE, "3H", VALID | 1, VALID | 4, VALID | 6)
    cpu.poke(0, enc("st.w", b=1, d=0) + enc("ld.w", b=1, d=2) +
             enc("ld.w", b=3, d=4) + enc("ld.w", b=5, d=6) + enc("st.w", b=1, d=0))
    cpu.set_reg(0, 0x12345678)
    cpu.set_reg(1, BASE + PAGE - 2)
    cpu.set_reg(3, ALIAS + 4 * PAGE)
    cpu.set_reg(5, BASE + PAGE)
    assert cpu.run(4) == 4
    assert (cpu.r[2], cpu.r[4], cpu.r[6]) == (0x12345678, 0x1234, 0x1234)
    assert cpu.take() == [
        ("write", 2 * PAGE - 2, 2, 0x5678), ("write", 4 * PAGE, 2, 0x1234),
        ("read", 2 * PAGE - 2, 2, 0x5678), ("read", 4 * PAGE, 2, 0x1234),
        ("read", 4 * PAGE, 4, 0x1234), ("read", 4 * PAGE, 4, 0x1234),
    ]
    model.copy(8 * PAGE, BASE + PAGE - 2, 4, 0)
    assert cpu.take() == [
        ("memcpy source", 2 * PAGE - 2, 2, b"\x78\x56"),
        ("memcpy source", 4 * PAGE, 2, b"\x34\x12"),
    ]
    # Replacing the second page changes the physical destination immediately.
    model.write(TABLE+2, "H", VALID | 6)
    cpu.set_reg(0, 0x5555aaaa)
    assert cpu.run(1) == 1
    assert model.read(BASE+PAGE-2, "I") == (0x5555aaaa,)
    assert model.read(4*PAGE, "H") == (0x1234,)
    assert cpu.take() == [("write", 2 * PAGE - 2, 2, 0xaaaa)]


def test_transient_store():
    a, b = (OrderedCore(((64, 4),)) for _ in range(2))
    for cpu in (a, b):
        cpu.set_mmio(lambda *_: False)
        cpu.poke(0, enc("st.b", b=1, d=0) + enc("st.b", b=1, d=2))
        cpu.set_reg(1, 64)
        cpu.set_reg(0, int(cpu is a))
        cpu.run(2)
    assert a.peek(64, 4) == b.peek(64, 4)
    with pytest.raises(AssertionError, match="sample RAM access 0"):
        a.check(b, "sample")


@pytest.fixture
def targets():
    targets = PointerBindings()
    targets.bind(64, 0x1e000c0, 0x1e00120)
    targets.bind(ALIAS + 64, 0x1e000d0, 0x1e00130)
    return targets


def test_only_complete_known_fields(targets):
    original = pack("<3I", 0x1e000c0, 0x1e000d0, 0x1e000c0)
    linked = pack("<3I", 0x1e000c0, 0x1e00130, 0x1e000c0)
    assert targets.expected(ALIAS + 60, original) == linked
    assert targets.expected(60, original[:7]) == original[:7]
    assert targets.expected(65, original[5:]) == original[5:]
    assert targets.expected(64, b"data") == b"data"
    with pytest.raises(ValueError):
        targets.bind(64, 0x1e000d0, 0x1e00120)


def test_ordered_pointer_stores_and_rom_spans(targets):
    a, b = (OrderedCore(((64, 8),)) for _ in range(2))
    for original, linked in ((0x1e000c0, 0x1e00120), (0x1e000d0, 0x1e00130)):
        a.events.append(("write", 64, 4, original))
        b.events.append(("write", 64, 4, linked))
        a.transfer("memcpy source", 64, pack("<II", original, 7))
        b.transfer("memcpy source", ALIAS + 64, pack("<II", linked, 7))
    a.check(b, "installed", targets)

    for wrong in (0x1e000c0, 0x1e00130, 0):
        for cpu, value in ((a, 0x1e000c0), (b, wrong)):
            cpu.events.extend([("write", 64, 4, value), ("write", 64, 4, 0)])
        with pytest.raises(AssertionError, match="target RAM access 0"):
            a.check(b, "target", targets)
    a.transfer("memcpy source", 64, pack("<II", 0x1e000c0, 0x1e000c0))
    b.transfer("memcpy source", 64, pack("<II", 0x1e00120, 0x1e00120))
    with pytest.raises(AssertionError, match="source at 0x44"):
        a.check(b, "adjacent", targets)


def test_linked_arguments_and_results(monkeypatch):
    class Echo:
        relocated = True

        def __init__(self, *, elf=None, app=None):
            self.handler = 0x1e00120 if elf else 0x1e000c0

        def at(self, name):
            return self.handler if name == "handler" else name

        def call(self, name, address, *, budget):
            return address

    pair = KernelPair("application.elf", b"", (), Echo)
    target = pair.bind_pointer(64, "handler")
    monkeypatch.setattr(pair, "check", lambda name: None)
    assert pair.call("echo", target, result=target) == target.original
    with pytest.raises(AssertionError):
        pair.call("echo", target.original, result=target)
    with pytest.raises(AssertionError):
        pair.call("echo", target, result=True)
    # The profile comes from the linked machine even if the name stays the same.
    monkeypatch.setattr(Echo, "relocated", False)
    with pytest.raises(AssertionError):
        KernelPair("application.elf", b"", (), Echo).address("handler")


def test_table_window_compares_both_locations():
    pair = KernelPair("application.elf", b"", (),
                      lambda **_: Mock(ram_order=None, relocated=True))
    for cpu in pair.both:
        cpu.cpu.get_reg.return_value = 0
        cpu.at.side_effect = lambda address: address
    location = LinkedAddress(0x1e000c0, 0x1e00120)
    pair.windows = ((location, 8),)
    pair.bind_pointer(location.original, LinkedAddress(0x1e000d0, 0x1e00130))
    pair.factory.load.return_value = pack("<II", 0x1e000d0, 7)
    pair.rebuilt.load.return_value = pack("<II", 0x1e00130, 7)
    pair.check("table")
    pair.factory.load.assert_called_once_with(location.original, 8)
    pair.rebuilt.load.assert_called_once_with(location.linked, 8)
    pair.rebuilt.load.return_value = pair.factory.load.return_value
    with pytest.raises(AssertionError, match="table RAM at 0x1e000c0"):
        pair.check("table")
