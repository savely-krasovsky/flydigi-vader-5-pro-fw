"""Check page programming without an image or a physical flash device."""

import pytest

from files import entry
from flash_port import ACTIVE, CACHE, CLOCK, HZ, PINS, SFC, SPI, TAGS, FlashPort, SpiFlash
from nor import BASE, LIMIT, MAPPED, PARTITION, VM_DATA, Nor
from sd_boot import PORT_B, ROUTE, SECONDARY
from storage import BUFFER
from vm import CURRENT, EMPTY, Vm


@pytest.fixture
def si(elf):
    return Nor(elf=elf)


def test_flash_placement(si, subtests):
    symbols = si.symbols
    assert symbols["norflash_open"] >= 0x1E00000
    for name in ("flash_address", "flash_offset", "nor_invalidate", "nor_read_id", "nor_busy",
                 "nor_erase", "nor_sleep", "nor_wake", "nor_suspend", "nor_resume",
                 "nor_program", "nor_select", "nor_select_delay", "nor_cache_prime",
                 "nor_wait", "nor_enter", "nor_leave", "nor_wait_ready", "nor_dma",
                 "nor_write_enable", "flash_cache_drop"):
        with subtests.test(name=name):
            assert symbols[name] >= symbols["__ram_code_start"]
            assert symbols[name] < symbols["__ram_code_end"]


def test_direct_transfer_whitening(si):
    # Check the bit taps against the polynomial recurrence for each
    # possible initial one-bit state and the two constant seeds.
    body = bytes(range(256)) * 2
    for seed in (0, 0xFFFF, *(1 << bit for bit in range(16))):
        state = seed
        expected = bytearray()
        for byte in body:
            expected.append(byte ^ (state & 255))
            state = ((state << 1) ^ (0x1021 if state & 0x8000 else 0)) & 0xFFFF
        si.store(BUFFER, body)
        si.call("flash_whiten", seed, BUFFER, len(body), budget=20000)
        assert si.load(BUFFER, len(body)) == expected


@pytest.mark.parametrize("write,event", [("norflash_write", "program"),
                                         ("norflash_dma_write", "program DMA")])
def test_nor_device_operations(si, write, event):
    # Call the SDK device callbacks directly, including their device argument.
    si.regs.update({ROUTE: 0, SECONDARY: 3, PORT_B: 0, SPI: 0xc09, PINS+8: 0})
    name, output, context = BUFFER + 16, BUFFER + 32, BUFFER + 48
    si.store(name, b"norflash\0")
    si.write(output, "I", 0)
    assert si.call(si.symbols["norflash_open"], name, output, context) == 0
    device, = si.read(output, "I")
    assert device != 0
    si.store(BUFFER, b"abc")
    assert si.call(si.symbols[write], device, BUFFER, 3, BASE + 254) == 3
    assert si.events == [(event, BASE + 254, b"ab"), (event, BASE + 256, b"c")]
    assert si.call(si.symbols["norflash_read"], device, BUFFER + 8, 3, BASE + 254) == 3
    assert si.load(BUFFER + 8, 3) == b"abc"
    assert si.call(si.symbols[write], device, BUFFER, 2, LIMIT - 1) == 0
    assert si.events == []


def test_boundary(si):
    body = bytes(range(256)) + b"abcd"
    si.store(BUFFER, body)
    assert si.call("sfc_write", BUFFER, BASE + 254, len(body)) == len(body)
    assert si.events == [("program", BASE + 254, body[:2]),
                         ("program", BASE + 256, body[2:258]),
                         ("program", BASE + 512, body[258:])]
    assert si.load(MAPPED + 254, len(body)) == body
    assert si.call("sfc_read", BUFFER, BASE + 256, 4) == 4
    assert si.load(BUFFER, 4) == body[2:6]


def test_capacity(si):
    for function in ("sfc_write", "sfc_dma_write"):
        assert si.call(function, BUFFER, LIMIT - 1, 2) == 2
        assert si.events == []


def test_id_cache(si):
    si.call("norflash_ioctl", 100, BUFFER)
    assert si.events == [("read ID",)]
    assert si.read(BUFFER, "I") == (si.jedec,)
    si.call("norflash_ioctl", 100, BUFFER)
    assert si.events == []


def test_unaligned_page_crossing_reaches_all_cache_ways(elf):
    si = FlashPort(elf=elf)
    page = MAPPED >> 12
    saved = si.regs[CACHE]
    si.seed_cache(page - 2)
    si.call("flash_cache_drop", MAPPED + 4095, 2, budget=15000)
    for index in range(128):
        expected = [0xC0000000 | (page - 2 + way) for way in range(4)]
        if index >= 126:
            expected[2] = 0
        if index <= 1:
            expected[3] = 0
        assert si.read(TAGS + index*16, "4I") == tuple(expected)
    assert si.regs[CACHE] == saved


def test_inclusive_lines(elf):
    si = FlashPort(elf=elf)
    si.seed_cache(MAPPED >> 12)
    si.call("nor_invalidate", BASE + 32, 32, budget=15000)
    for i in range(128):
        tag, other = si.read(TAGS + 16*i, "II")
        assert tag == (0 if i <= 2 else 0xC0000000 | (MAPPED >> 12))
        assert other == 0xC0000000 | (MAPPED >> 12) + 1
    assert si.read(CLOCK, "I") == (HZ,)
    assert si.read(ACTIVE, "B") == (0,)
    assert si.events == [("suspend",), ("resume",)]


def test_three_byte_address(elf):
    si = SpiFlash(elf=elf)
    for offset in (0, 0xff, 0x100, 0xffff, 0x10000, 0xffffff, 0xfe123456):
        si.regs[SFC] = 1
        si.responses = iter([0x5a])
        assert si.call("nor_read", BUFFER, offset, 1) == 1
        header = bytes([3]) + offset.to_bytes(4, "big")[1:]
        expected = [(1, False, byte) for byte in header] + [(1, True, 0x5a)]
        assert si.events == [("suspend",), ("SPI0", expected), ("resume",)]
        assert si.load(BUFFER, 1) == b"\x5a"


def test_quad_continuous(elf):
    si = SpiFlash(elf=elf)
    si.regs[SFC] = 0x701
    si.responses = iter([0, 0, 1, 2, 3])
    assert si.call("nor_read", BUFFER, 0x123456, 3) == 3
    assert si.load(BUFFER, 3) == b"\1\2\3"
    tx = [(4, False, byte) for byte in (0x12, 0x34, 0x56, 0xA0)]
    rx = [(4, True, byte) for byte in (0, 0, 1, 2, 3)]
    assert si.events == [("suspend",), ("SPI0", tx + rx), ("resume",)]


def test_id(elf):
    si = SpiFlash(elf=elf)
    si.regs[SFC] = 0x601
    si.responses = iter([0xC8, 0x40, 0x13, 0])
    si.call("norflash_ioctl", 100, BUFFER)
    assert si.read(BUFFER, "I") == (0xC84013,)
    assert si.events[1][1] == [(1, False, 255)]*2
    assert si.events[2][1][0] == (1, False, 0x9F)
    assert (si.events[3][1] == [(1, False, 0xBB)]
            + [(2, False, byte) for byte in (0, 0, 0, 0xA0)] + [(2, True, 0)])


def test_dma_page_split(elf):
    class SpiVm(SpiFlash, Vm):
        pass

    si = SpiVm(elf=elf)
    si.start_stacks()
    # The preceding record leaves room for a header and four body
    # bytes on the first page. Only body transfers may use DMA.
    si.prepare(CURRENT, EMPTY, entry(21, bytes(240)))
    assert si.call("vm_start", budget=500000) == 0
    data = bytes(range(256))*2
    si.store(BUFFER, data)
    si.cycles.clear()
    assert si.call("vm_write_dma", 121, BUFFER, len(data), budget=120000) == len(data)
    assert si.load(VM_DATA + 248, len(data) + 4) == entry(121, data)
    ops = [len(e[1])-4 for e in si.events if e[0] == "SPI0" and e[1][0][2] == 2]
    assert ops == [4, 4, 256, 252]
    dma = [(reg, value) for reg, write, value in si.cycles
           if write and reg in (SPI + 12, SPI + 16)]
    assert dma == [(SPI + 12, BUFFER), (SPI + 16, 4),
                 (SPI + 12, BUFFER + 4), (SPI + 16, 256),
                 (SPI + 12, BUFFER + 260), (SPI + 16, 252)]
    assert si.load(BUFFER, len(data)) == data
    assert si.call("nor_erase", 204, PARTITION + 267, budget=15000) == 0
    assert si.load(VM_DATA + 252, 512) == data[:4] + b"\xff"*256 + data[260:]


def test_limit(elf):
    si = SpiFlash(elf=elf)
    for command in (200, 201, 204):
        assert si.call("nor_erase", command, LIMIT + 1) == 0xFFFFFFFF
        assert si.events == []
