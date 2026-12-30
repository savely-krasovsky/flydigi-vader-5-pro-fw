"""Task registry, stack reservations and embedded mailbox storage."""

import pytest

from addresses import at, field
from kernel import RUNNING, SCHEDULER
from memory import Stacks

NAME = 0x7200


@pytest.fixture
def si(elf):
    machine = Stacks(elf=elf)
    machine.start_stacks()
    machine.call("mailbox_init")
    return machine


def launch(si, name):
    si.write(NAME, "12s", name)
    si.call("task_create", 0x1DF0000, 0, NAME)
    task = si.call("xTaskGetHandle", NAME)
    assert task
    return task


def test_config(si):
    bt = launch(si, b"btmainstack")
    assert si.read(bt + field("Task.stack_words"), "I") == (1280,)
    assert si.read(bt + field("Task.priority"), "I") == (5,)
    assert si.call("os_current_task") == si.symbols["bt_main_name"]
    queue = si.call("mailbox_find", bt)
    assert si.read(queue + field("Queue.capacity"), "II") == (192, 4)
    assert si.read(queue + field("Queue.type"), "B") == (5,)
    timer = launch(si, b"systimer")
    assert si.read(RUNNING, "I") == (timer,)
    assert si.call("mailbox_find", timer) == 0


def test_task_argument(si):
    si.write(NAME, "12s", b"sys_event")
    assert si.call("task_create", 0x1DF0000, 0x12345678, NAME) == 0
    task, = si.read(RUNNING, "I")
    stack, = si.read(task + field("Task.stack_pointer"), "I")
    assert si.read(stack + field("Context.general"), "I") == (0x12345678,)


def test_delete_and_reuse(si):
    launch(si, b"sys_event")
    old = launch(si, b"app_core")
    assert si.read(at("stacks", "used"), "B") == (2,)
    si.call("os_task_del", NAME)
    assert si.call("xTaskGetHandle", NAME) == 0
    assert si.read(SCHEDULER, "I") == (1,)
    assert si.read(at("stacks", "used"), "B") == (1,)
    assert launch(si, b"app_core") == old


def test_mailbox_header(si):
    task = launch(si, b"app_core")
    queue = si.call("mailbox_find", task)
    storage, = si.read(queue, "I")
    args, message = NAME + 32, NAME + 64
    si.write(args, "3I", 17, 31, 47)
    assert si.call("os_taskq_post_type", NAME, 0xAB1234, 3, args) == 0
    assert si.read(storage, "4I") == (0xAB123403, 17, 31, 47)
    assert si.call("task_wait", message) == 13
    assert si.read(message, "4I") == (0xAB1234, 17, 31, 47)


def test_opaque_message_words(si):
    launch(si, b"app_core")
    # SI copies whole words even from an unaligned payload.
    args, message = NAME + 33, NAME + 64
    payload = bytes((0x80, 1, 0xFF, 0, 2, 3, 4, 5))
    si.store(args, payload)
    assert si.call("os_taskq_post_type", NAME, 0x400001, 2, args) == 0
    si.store(args, bytes(8))
    assert si.call("task_wait", message) == 13
    assert si.load(message + 4, 8) == payload


def test_cancel_keeps_fifo_order(si):
    launch(si, b"app_core")
    args = NAME + 32
    message = NAME + 64
    for index, kind in enumerate((0x400004, 0x400007, 0x400004, 0x400008)):
        si.write(args, "I", index)
        assert si.call("os_taskq_post_type", NAME, kind, 1, args) == 0
    assert si.call("os_taskq_del_type", NAME, 0x400004) == 0
    for kind, index in ((0x400007, 1), (0x400008, 3)):
        assert si.call("task_wait", message) == 13
        assert si.read(message, "II") == (kind, index)
    assert si.call("os_taskq_del_type", NAME, 0x400004) == 23
