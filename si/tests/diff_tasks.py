"""Run the configured SI tasks through creation, lookup and teardown."""

from diff_memory import MemoryPair
from machine import require
from memory import Stacks

TASK_WINDOWS = ((0x4FB8, 12), (0x28E4, 52), (0x11694, 0x1E8),
                (0x2CC00, 0x3380), (0x28000, 0x3F00))
NAMES = (b"app_core", b"sys_event", b"btctrler", b"btstack", b"systimer",
         b"usb_msd", b"user_main", b"btmainstack", b"dw_update")
NAME = 0x7200
HANDLE = NAME + 32


def boot(elf, app):
    pair = MemoryPair(elf, app, (*TASK_WINDOWS, (NAME, 256)), Stacks)
    for machine in pair.both:
        machine.start_stacks()
    pair.call("mailbox_init", 0x279C)
    return pair


def compare(elf, app):
    pair = boot(elf, app)
    for i, name in enumerate(NAMES):
        for machine in pair.both:
            machine.write(NAME, "16s", name)
        canonical = pair.call("task_name", 0x1E29960, NAME, result=True)
        require(pair.factory.load(canonical, len(name) + 1) == name + b"\0", "Canonical task name")
        pair.call("task_launch", 0x1E29986, 0x1DF0000 + 2 * i, NAME)
        task = pair.call("task_find", 0x14EA, NAME, result=True)
        queue = pair.call("mailbox_find", 0x1552, task, result=True)
        require(bool(queue) == (name not in (b"sys_event", b"systimer")), "Task mailbox")
        pair.call("task_current_name", 0x20E0, result=True)
    for machine in pair.both:
        machine.write(NAME, "16s", b"another-thread")
    pair.call("task_name", 0x1E29960, NAME, result=True)
    pair.call("task_create", 0x21EA, 0x1DF0400, NAME, 512, 255, HANDLE, result=True)
    task, = pair.factory.read(HANDLE, "I")
    require(pair.factory.load(task + 8, 12) == b"another-thr\0", "Task truncation")
    require(pair.factory.read(task + 60, "I") == (7,), "Priority cap")
    for name in (b"not-alive", *reversed(NAMES), b"another-thr"):
        for machine in pair.both:
            machine.write(NAME, "16s", name)
        pair.call("task_delete", 0x248A, NAME, budget=20000)
    return pair.results()
