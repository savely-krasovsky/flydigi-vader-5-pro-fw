"""Variable-length packets in the controller pool."""

import unittest

from machine import ELF, Machine

POOL = 0xB55C


class BufferTests(unittest.TestCase):
    def setUp(self):
        self.si = Machine(elf=ELF)
        self.si.call("buffer_init", POOL, 512)

    def test_channel(self):
        call = self.si.call
        first = call("buffer_alloc", POOL, 10)
        second = call("buffer_alloc", POOL, 24)
        self.assertEqual(call("buffer_size", first), 40)
        for ptr in (first, first, second):
            call("buffer_push", ptr)
        self.assertEqual(call("buffer_pop", POOL), first)
        self.assertEqual(call("buffer_pop", POOL), second)
        self.assertEqual(call("buffer_pop", POOL), 0)
        # Reading a packet keeps its place until release.
        call("buffer_push", second)
        call("buffer_push", first)
        self.assertEqual(call("buffer_pop", POOL), first)
        call("buffer_release", first)
        call("buffer_release", second)
        self.assertEqual(call("buffer_pop", POOL), 0)
        self.assertEqual(call("buffer_largest", POOL), 440)

    def test_tail_and_wrap(self):
        call = self.si.call
        self.assertEqual(call("buffer_capacity", POOL, 100), 3)
        first, second = (call("buffer_alloc", POOL, 100) for _ in range(2))
        call("buffer_release", first)
        third = call("buffer_alloc", POOL, 100)
        self.assertGreater(third, second)
        fourth = call("buffer_alloc", POOL, 100)
        self.assertEqual(first, fourth)
        call("buffer_shrink", third, 4)
        self.assertEqual(call("buffer_size", third), 32)
        self.assertEqual(call("buffer_largest", POOL), 152)

    def test_small_tail(self):
        call = self.si.call
        # A remainder exactly the size of a free-list node is absorbed.
        first = call("buffer_alloc", POOL, 428)
        self.assertEqual(call("buffer_size", first), 468)
        self.assertEqual(call("buffer_alloc", POOL, 1), 0)
        call("buffer_release", first)
        self.assertEqual(call("buffer_largest", POOL), 440)


class ControllerPoolTests(unittest.TestCase):
    def setUp(self):
        from kernel import seed_scheduler
        self.si = Machine(elf=ELF)
        seed_scheduler(self.si)
        self.si.call("bulk_start")

    def test_quota(self):
        call = self.si.call
        call("receive_limit", 0, 1)
        self.assertEqual(call("receive_available", 0, 100), 0)
        packet = call("receive_alloc", 0, 100)
        self.assertEqual(self.si.read(0x114C4, "BxH"), (1, 160))
        self.assertEqual(call("receive_alloc", 0, 1), 0)
        self.assertTrue(call("receive_alloc", 1, 1))
        call("receive_release", packet)
        self.assertEqual(self.si.read(0x114C4, "BxH"), (1, 0))

    def test_full_tx_pool(self):
        from machine import RETURN
        call = self.si.call
        packet = call("transmit_alloc", 2976)
        self.assertEqual(packet, 0xA95C + 72)
        self.assertEqual(call("bt_malloc", 1), 0)
        self.assertGreaterEqual(call("lmp_malloc", 272), POOL)
        cpu = self.si.cpu
        wait = self.si.symbols["semaphore_wait"]
        targets = (wait, wait + 0x2000000) if wait < 0x30000 else (wait,)
        for target in targets:
            cpu.add_breakpoint(target)
        cpu.pc = self.si.symbols["transmit_alloc"]
        cpu.set_reg("rets", RETURN)
        cpu.set_reg(0, 17)
        self.assertIn(self.si.resume(cpu.pc, 5000, targets), targets)
        self.assertEqual(tuple(cpu.r[:2]), (0x114CC, 0))
