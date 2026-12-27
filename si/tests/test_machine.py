"""Passive PI32v2 observations must preserve control flow and call budgets."""

import unittest

from kernel import QUEUE, STORAGE, members
from machine import ELF, MEMCPY, RETURN, Machine


class ObserverTests(unittest.TestCase):
    def test_nested_calls(self):
        args = (3, 8, STORAGE, QUEUE, 0)
        reference = Machine(elf=ELF)
        self.assertEqual(reference.call("queue_init", *args), QUEUE)
        budget = reference.cpu.steps
        model = Machine(elf=ELF)
        entries = []
        model.observe_call(model.symbols["list_init"], lambda item, *_: entries.append(item))
        self.assertEqual(model.call("queue_init", *args, budget=budget), QUEUE)
        self.assertEqual(entries, [QUEUE+16, QUEUE+36])
        self.assertEqual(model.cpu.steps, budget)
        self.assertEqual(model.load(QUEUE, 80), reference.load(QUEUE, 80))
        for address in entries:
            self.assertEqual(list(members(model, address)), [])

        entries.clear()
        with self.assertRaisesRegex(AssertionError, "Execution budget exhausted"):
            model.call("queue_init", *args, budget=budget-1)
        self.assertEqual(entries, [QUEUE+16, QUEUE+36])

    def test_initial_entry_and_alias(self):
        model = Machine(elf=ELF)
        address = model.symbols["list_init"]
        entries = []
        model.observe_call(address+0x2000000, lambda *args: entries.append(args))
        for pc in (address, address+0x2000000):
            model.call(pc, QUEUE, 1, 2, 3)
        self.assertEqual(entries, [(QUEUE, 1, 2, 3)]*2)
        self.assertEqual(list(members(model, QUEUE)), [])

    def test_conflicts(self):
        model = Machine(elf=ELF)
        address = model.symbols["queue_init"]
        model.observe_call(address, lambda *_: None)
        for entry in (address, address+0x2000000):
            with self.assertRaisesRegex(AssertionError, "Conflicting hook"):
                model.hook(entry, lambda *_: None)
            with self.assertRaisesRegex(AssertionError, "Observer conflicts with stop"):
                model.resume(entry, 1, (entry,))
        for entry in (address, MEMCPY, RETURN):
            with self.assertRaisesRegex(AssertionError, "Conflicting call observer"):
                model.observe_call(entry, lambda *_: None)
