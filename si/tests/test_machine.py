"""Passive PI32v2 observations must preserve control flow and call budgets."""

import pytest

from addresses import field, size
from kernel import QUEUE, STORAGE, members
from machine import MEMCPY, RETURN, Machine


def test_nested_calls(elf):
    args = (3, 8, STORAGE, QUEUE, 0)
    reference = Machine(elf=elf)
    assert reference.call("xQueueGenericCreateStatic", *args) == QUEUE
    budget = reference.cpu.steps
    model = Machine(elf=elf)
    entries = []
    lists = [QUEUE + field("Queue.senders"), QUEUE + field("Queue.receivers")]
    model.observe_call("vListInitialise", lambda item, *_: entries.append(item))
    assert model.call("xQueueGenericCreateStatic", *args, budget=budget) == QUEUE
    assert entries == lists
    assert model.cpu.steps == budget
    assert model.load(QUEUE, size("Queue")) == reference.load(QUEUE, size("Queue"))
    for address in entries:
        assert list(members(model, address)) == []

    entries.clear()
    with pytest.raises(AssertionError, match="Execution budget exhausted"):
        model.call("xQueueGenericCreateStatic", *args, budget=budget-1)
    assert entries == lists


def test_initial_entry_and_alias(elf):
    model = Machine(elf=elf)
    address = model.symbols["vListInitialise"]
    entries = []
    model.observe_call(address+0x2000000, lambda *args: entries.append(args))
    for pc in (address, address+0x2000000):
        model.call(pc, QUEUE, 1, 2, 3)
    assert entries == [(QUEUE, 1, 2, 3)]*2
    assert list(members(model, QUEUE)) == []


def test_conflicts(elf):
    model = Machine(elf=elf)
    address = model.symbols["xQueueGenericCreateStatic"]
    model.observe_call(address, lambda *_: None)
    for entry in (address, address+0x2000000):
        with pytest.raises(AssertionError, match="Conflicting hook"):
            model.hook(entry, lambda *_: None)
        with pytest.raises(AssertionError, match="Observer conflicts with stop"):
            model.resume(entry, 1, (entry,))
    for entry in (address, MEMCPY, RETURN):
        with pytest.raises(AssertionError, match="Conflicting call observer"):
            model.observe_call(entry, lambda *_: None)
