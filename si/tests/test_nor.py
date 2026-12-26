"""Check page programming without an image or a physical flash device."""

import unittest

from machine import ELF
from nor import BASE, LIMIT, MAPPED, Nor
from storage import BUFFER


class NorTests(unittest.TestCase):
    def setUp(self):
        self.si = Nor(elf=ELF)

    def test_flash_placement(self):
        symbols = self.si.symbols
        self.assertGreaterEqual(symbols["flash_open"], 0x1E00000)
        for name in ("flash_address", "flash_offset", "nor_invalidate", "nor_read_id", "nor_busy",
                     "nor_erase", "nor_sleep", "nor_wake", "nor_suspend", "nor_resume",
                     "nor_program", "nor_select", "nor_select_delay", "nor_cache_prime",
                     "nor_wait", "nor_enter", "nor_leave", "nor_wait_ready", "nor_dma",
                     "nor_write_enable", "flash_cache_drop"):
            with self.subTest(name=name):
                self.assertGreaterEqual(symbols[name], symbols["__ram_code_start"])
                self.assertLess(symbols[name], symbols["__ram_code_end"])

    def test_direct_transfer_whitening(self):
        # Check the bit taps against the polynomial recurrence for each
        # possible initial one-bit state and the two constant seeds.
        body = bytes(range(256)) * 2
        for seed in (0, 0xFFFF, *(1 << bit for bit in range(16))):
            state = seed
            expected = bytearray()
            for byte in body:
                expected.append(byte ^ (state & 255))
                state = ((state << 1) ^ (0x1021 if state & 0x8000 else 0)) & 0xFFFF
            self.si.store(BUFFER, body)
            self.si.call("flash_whiten", seed, BUFFER, len(body), budget=20000)
            self.assertEqual(self.si.load(BUFFER, len(body)), expected)

    def test_boundary(self):
        body = bytes(range(256)) + b"abcd"
        self.si.store(BUFFER, body)
        self.assertEqual(self.si.call("flash_write", BUFFER, BASE + 254, len(body)), len(body))
        self.assertEqual(self.si.events, [("program", BASE + 254, body[:2]),
                                          ("program", BASE + 256, body[2:258]),
                                          ("program", BASE + 512, body[258:])])
        self.assertEqual(self.si.load(MAPPED + 254, len(body)), body)
        self.assertEqual(self.si.call("flash_read", BUFFER, BASE + 256, 4), 4)
        self.assertEqual(self.si.load(BUFFER, 4), body[2:6])

    def test_capacity(self):
        self.assertEqual(self.si.call("flash_write_at", BUFFER, 2, LIMIT - 1), 0)
        self.assertEqual(self.si.call("flash_write", BUFFER, LIMIT - 1, 2), 2)
        self.assertEqual(self.si.events, [])

    def test_id_cache(self):
        self.si.call("flash_control", 100, BUFFER)
        self.assertEqual(self.si.events, [("read ID",)])
        self.assertEqual(self.si.read(BUFFER, "I"), (self.si.jedec,))
        self.si.call("flash_control", 100, BUFFER)
        self.assertEqual(self.si.events, [])


class CacheTests(unittest.TestCase):
    def test_unaligned_page_crossing_reaches_all_cache_ways(self):
        from flash_port import CACHE, TAGS, FlashPort
        si = FlashPort(elf=ELF)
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
            self.assertEqual(si.read(TAGS + index*16, "4I"), tuple(expected))
        self.assertEqual(si.regs[CACHE], saved)

    def test_inclusive_lines(self):
        from flash_port import ACTIVE, CLOCK, HZ, TAGS, FlashPort
        si = FlashPort(elf=ELF)
        si.seed_cache(MAPPED >> 12)
        si.call("nor_invalidate", BASE + 32, 32, budget=15000)
        for i in range(128):
            tag, other = si.read(TAGS + 16*i, "II")
            self.assertEqual(tag, 0 if i <= 2 else 0xC0000000 | (MAPPED >> 12))
            self.assertEqual(other, 0xC0000000 | (MAPPED >> 12) + 1)
        self.assertEqual(si.read(CLOCK, "I"), (HZ,))
        self.assertEqual(si.read(ACTIVE, "B"), (0,))
        self.assertEqual(si.events, [("suspend",), ("resume",)])


class SpiReadTests(unittest.TestCase):
    def test_three_byte_address(self):
        from flash_port import SFC, SpiFlash
        si = SpiFlash(elf=ELF)
        for offset in (0, 0xff, 0x100, 0xffff, 0x10000, 0xffffff, 0xfe123456):
            si.regs[SFC] = 1
            si.responses = iter([0x5a])
            self.assertEqual(si.call("nor_read", BUFFER, offset, 1), 1)
            header = bytes([3]) + offset.to_bytes(4, "big")[1:]
            expected = [(1, False, byte) for byte in header] + [(1, True, 0x5a)]
            self.assertEqual(si.events, [("suspend",), ("SPI0", expected), ("resume",)])
            self.assertEqual(si.load(BUFFER, 1), b"\x5a")

    def test_quad_continuous(self):
        from flash_port import SFC, SpiFlash
        si = SpiFlash(elf=ELF)
        si.regs[SFC] = 0x701
        si.responses = iter([0, 0, 1, 2, 3])
        self.assertEqual(si.call("nor_read", BUFFER, 0x123456, 3), 3)
        self.assertEqual(si.load(BUFFER, 3), b"\1\2\3")
        tx = [(4, False, byte) for byte in (0x12, 0x34, 0x56, 0xA0)]
        rx = [(4, True, byte) for byte in (0, 0, 1, 2, 3)]
        self.assertEqual(si.events, [("suspend",), ("SPI0", tx + rx), ("resume",)])

    def test_id(self):
        from flash_port import SFC, SpiFlash
        si = SpiFlash(elf=ELF)
        si.regs[SFC] = 0x601
        si.responses = iter([0xC8, 0x40, 0x13, 0])
        si.call("flash_control", 100, BUFFER)
        self.assertEqual(si.read(BUFFER, "I"), (0xC84013,))
        self.assertEqual(si.events[1][1], [(1, False, 255)]*2)
        self.assertEqual(si.events[2][1][0], (1, False, 0x9F))
        self.assertEqual(si.events[3][1], [(1, False, 0xBB)]
                         + [(2, False, byte) for byte in (0, 0, 0, 0xA0)] + [(2, True, 0)])


class SpiWriteTests(unittest.TestCase):
    def test_dma_page_split(self):
        from files import entry
        from flash_port import SPI, SpiFlash
        from nor import PARTITION, VM_DATA
        from vm import CURRENT, EMPTY, Vm

        class SpiVm(SpiFlash, Vm):
            pass

        si = SpiVm(elf=ELF)
        si.start_stacks()
        # The preceding record leaves room for a header and four body
        # bytes on the first page. Only body transfers may use DMA.
        si.prepare(CURRENT, EMPTY, entry(21, bytes(240)))
        self.assertEqual(si.call("vm_start", budget=500000), 0)
        data = bytes(range(256))*2
        si.store(BUFFER, data)
        si.cycles.clear()
        self.assertEqual(si.call("vm_write_dma", 121, BUFFER, len(data), budget=120000), len(data))
        self.assertEqual(si.load(VM_DATA + 248, len(data) + 4), entry(121, data))
        ops = [len(e[1])-4 for e in si.events if e[0] == "SPI0" and e[1][0][2] == 2]
        self.assertEqual(ops, [4, 4, 256, 252])
        dma = [(reg, value) for reg, write, value in si.cycles
               if write and reg in (SPI + 12, SPI + 16)]
        self.assertEqual(dma, [(SPI + 12, BUFFER), (SPI + 16, 4),
                               (SPI + 12, BUFFER + 4), (SPI + 16, 256),
                               (SPI + 12, BUFFER + 260), (SPI + 16, 252)])
        self.assertEqual(si.load(BUFFER, len(data)), data)
        self.assertEqual(si.call("nor_erase", 204, PARTITION + 267, budget=15000), 0)
        self.assertEqual(si.load(VM_DATA + 252, 512), data[:4] + b"\xff"*256 + data[260:])

    def test_limit(self):
        from flash_port import SpiFlash
        si = SpiFlash(elf=ELF)
        for command in (200, 201, 204):
            self.assertEqual(si.call("nor_erase", command, LIMIT + 1), 0xFFFFFFFF)
            self.assertEqual(si.events, [])
