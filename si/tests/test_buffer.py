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

    def test_alignment_and_split_threshold(self):
        call = self.si.call
        pool = call("buffer_init", POOL + 1, 256)
        self.assertEqual(pool, POOL + 4)
        self.assertEqual(call("buffer_largest", pool), 180)
        packet = call("buffer_alloc", pool, 100)
        self.assertEqual(packet, pool + 72)
        # A 24-byte tail cannot hold a second packet header. At 28
        # bytes it can be returned and merged with the next free block.
        call("buffer_shrink", packet, 73)
        self.assertEqual(call("buffer_size", packet), 128)
        call("buffer_shrink", packet, 72)
        self.assertEqual(call("buffer_size", packet), 100)
        self.assertEqual(call("buffer_largest", pool), 80)
        call("buffer_release", packet)
        self.assertEqual(call("buffer_largest", pool), 180)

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


class ControllerPacketTests(unittest.TestCase):
    def setUp(self):
        self.si = Machine(elf=ELF)
        self.pool = self.si.call("packet_pool_init", 0xE5AC, 512)

    def test_claim_and_requeue(self):
        call = self.si.call
        first = call("packet_alloc", self.pool, 3)
        second = call("packet_alloc", self.pool, 9)
        for packet in (first, second):
            call("packet_push", packet)
        self.assertEqual(call("packet_pop", self.pool), first)
        self.assertEqual(call("packet_pop", self.pool), second)
        self.assertEqual(call("packet_pop", self.pool), 0)
        self.assertFalse(call("packet_pool_empty", self.pool))
        call("packet_push", first)
        self.assertEqual(call("packet_pop", self.pool), first)
        self.assertEqual(call("packet_pop", self.pool), 0)
        call("packet_pool_clear", self.pool)
        self.assertTrue(call("packet_pool_empty", self.pool))
        self.assertEqual(call("packet_alloc", self.pool, 452), first)

    def test_fragmentation(self):
        call = self.si.call
        a, b, c = (call("packet_alloc", self.pool, 100) for _ in range(3))
        call("packet_release", b)
        self.assertFalse(call("packet_alloc", self.pool, 101))
        self.assertEqual(call("packet_alloc", self.pool, 99), b)
        for packet in (a, c, b):
            call("packet_release", packet)
        self.assertFalse(call("packet_alloc", self.pool, 453))
        self.assertEqual(call("packet_alloc", self.pool, 452), a)
