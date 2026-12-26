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
