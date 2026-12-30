"""Queue and task invariants on the PI32v2 CPU, without the stock application."""

from addresses import at, field, size
from context import Contexts
from kernel import (DEADLINE, ITEMS, LIST, LOCK_DEPTH, MAX, OVERFLOW, PENDING_READY, QUEUE, RUNNING,
                    SELECTED, STORAGE, SUSPENDED, TICKS, WRAPS, empty, members, seed_scheduler,
                    switch)
from media import MASS_LOCK

SENDERS, RECEIVERS = field("Queue.senders"), field("Queue.receivers")
COUNT, RECURSION = field("Queue.count"), field("Queue.recursion")
ITEM = size("TaskNode")


def test_task_order(si):
    si.call("vListInitialise", LIST)
    for i, key in enumerate((4, 2, 4, 0xFFFFFFFF, 0, 0xFFFFFFFF)):
        node = ITEMS + ITEM * i
        si.write(node, "I8xI", key, i)
        si.call("vListInsert", LIST, node)
    assert list(members(si, LIST)) == [4, 1, 0, 2, 3, 5]
    si.write(LIST + 4, "I", ITEMS)
    assert si.call("uxListRemove", ITEMS) == 5
    assert si.read(LIST + 4, "I") == (ITEMS + ITEM,)
    si.call("vListInsertEnd", LIST, ITEMS)
    assert list(members(si, LIST)) == [4, 0, 1, 2, 3, 5]
    assert si.read(LOCK_DEPTH, "I") == (0,)


def test_task_message_argument_limit(si):
    for count in (-1, 9):
        assert si.call("os_taskq_post_msg", 0, count) == 24


def test_scheduler_ram(si, subtests):
    for name in (
        "interrupt_masked", "mailbox_find", "mass_lock_destroy",
        "os_current_task", "os_mutex_create", "os_mutex_pend", "os_mutex_post", "os_sem_create",
        "os_sem_pend", "os_sem_post", "os_task_create", "os_task_del", "os_taskq_post_msg",
        "os_taskq_post_type", "os_time_dly", "prvAddCurrentTaskToDelayedList",
        "prvCopyDataFromQueue", "prvCopyDataToQueue", "prvDeleteTCB", "prvIsQueueEmpty",
        "prvResetNextTaskUnblockTime", "prvUnlockQueue", "task_flush", "task_wait",
        "uxListRemove", "uxQueueMessagesWaiting",
        "uxQueueSpacesAvailable", "vListInitialise", "vListInsert", "vListInsertEnd", "vPortYield",
        "vQueueDelete", "vTaskPlaceOnEventList", "vTaskSetTimeOutState",
        "xQueueCreateCountingSemaphoreStatic", "xQueueCreateMutexStatic",
        "xQueueGenericCreateStatic", "xQueueGenericReceive",
        "xQueueGenericSend", "xQueueGenericSendFromISR", "xQueueGiveFromISR",
        "xQueueGiveMutexRecursive", "xQueueReceiveFromISR", "xQueueTakeMutexRecursive",
        "xTaskCheckForTimeOut", "xTaskCreate", "xTaskGetCurrentTaskHandle",
        "xTaskGetHandle", "xTaskIncrementTick", "xTaskRemoveFromEventList", "xTaskResumeAll",
        "xTaskSwitchContext",
    ):
        with subtests.test(name=name):
            address = si.symbols[name]
            assert address >= si.symbols["__ram_code_start"]
            assert address < si.symbols["__ram_code_end"]


def test_static_queue(si):
    assert si.call("xQueueGenericCreateStatic", 3, 8, STORAGE, QUEUE, 0) == QUEUE
    assert si.read(QUEUE, "4I") == (STORAGE, STORAGE + 24, STORAGE, STORAGE + 16)
    assert si.read(QUEUE + COUNT, "3IbbB") == (0, 3, 8, -1, -1, 1)
    assert list(members(si, QUEUE + SENDERS)) == []
    assert list(members(si, QUEUE + RECEIVERS)) == []


def test_mass_lock_destroy(si):
    si.call("os_mutex_create", MASS_LOCK)
    before = si.load(MASS_LOCK, size("Queue"))
    kind = field("Queue.type")
    assert (before[field("Queue.is_static")], before[kind]) == (1, 1)
    si.call("mass_lock_destroy")
    assert si.load(MASS_LOCK, size("Queue")) == before[:kind] + b"\0" + before[kind + 1:]


def test_counting_semaphore(si):
    si.call("os_sem_create", QUEUE, 7)
    assert si.read(QUEUE, "4I") == (QUEUE,) * 4
    assert si.read(QUEUE + COUNT, "3I") == (7, 255, 0)
    assert si.read(QUEUE + field("Queue.type"), "B") == (2,)


def test_round_robin(si):
    _, low, high, peer = seed_scheduler(si, (0, 3, 7, 7))
    for task in (high, peer, high, peer):
        assert si.call("xTaskSwitchContext") == 1
        assert si.read(SELECTED, "I") == (task,)
    si.write(STORAGE, "12s", b"thread1")
    assert si.call("xTaskGetHandle", STORAGE) == low


def test_wrap(si):
    idle, task = seed_scheduler(si, now=MAX - 1)
    si.call("os_time_dly", 3)
    switch(si)
    assert si.call("xTaskGetCurrentTaskHandle") == idle
    assert si.call("xTaskIncrementTick") == 0
    assert si.call("xTaskIncrementTick") == 0
    assert si.read(WRAPS, "I") == (1,)
    assert si.call("xTaskIncrementTick") == 1
    assert si.read(TICKS, "I") == (1,)
    assert list(members(si, at("pxReadyTasksLists", "[3]"))) == [task]


def test_forever_is_an_event_wait_only(si):
    for allow_forever, destination in ((False, OVERFLOW), (True, SUSPENDED)):
        _, task = seed_scheduler(si, now=17)
        si.write(task + field("Task.delay_aborted"), "B", 1)
        si.call("vTaskSuspendAll")
        si.call("prvAddCurrentTaskToDelayedList", MAX, int(allow_forever))
        assert si.read(task + field("Task.delay_aborted"), "B") == (0,)
        assert si.read(task + field("Task.state"), "I") == (0 if allow_forever else 16,)
        assert list(members(si, destination)) == [task]
        assert si.read(DEADLINE, "I") == (MAX,)
        assert si.read(LOCK_DEPTH, "I") == (1,)
        si.call("xTaskResumeAll")
        assert si.read(LOCK_DEPTH, "I") == (0,)


def test_deferred_wakeup(si):
    idle, task = seed_scheduler(si)
    empty(si, LIST)
    si.call("vTaskPlaceOnEventList", LIST, MAX)
    si.call("os_time_dly", 0)
    switch(si)
    assert si.call("xTaskGetCurrentTaskHandle") == idle
    si.call("vTaskSuspendAll")
    assert si.call("xTaskRemoveFromEventList", LIST) == 1
    assert list(members(si, PENDING_READY)) == [task]
    assert list(members(si, SUSPENDED)) == [task]
    assert si.call("xTaskResumeAll") == 1
    switch(si)
    assert si.call("xTaskGetCurrentTaskHandle") == task
    assert list(members(si, PENDING_READY)) == []
    assert list(members(si, SUSPENDED)) == []
    assert si.read(LOCK_DEPTH, "I") == (0,)


def test_isr_does_not_consume(si):
    seed_scheduler(si)
    si.call("os_sem_create", QUEUE, 1)
    si.cpu.set_reg("icfg", 0x208)
    assert si.call("os_sem_pend", QUEUE, 0) == 3
    assert si.call("uxQueueMessagesWaiting", QUEUE) == 1
    full = (-14) & MAX
    for previous in range(1, 261):
        assert si.call("os_sem_post", QUEUE) == (0 if previous < 255 else full)
    assert si.call("uxQueueMessagesWaiting", QUEUE) == 255
    si.cpu.set_reg("icfg", 0x300)
    assert si.call("os_sem_pend", QUEUE, 0) == 0
    assert si.call("uxQueueMessagesWaiting", QUEUE) == 254
    assert si.call("os_sem_post", QUEUE) == 0
    assert si.call("os_sem_post", QUEUE) == full


def test_fifo_wrap_and_peek(si):
    si.call("xQueueGenericCreateStatic", 2, 4, STORAGE, QUEUE, 0)
    src, dest = STORAGE + 32, STORAGE + 64
    si.write(src, "3I", 10, 11, 12)
    assert si.call("xQueueGenericSend", QUEUE, src, 0, 0) == 1
    assert si.call("xQueueGenericSend", QUEUE, src + 4, 0, 0) == 1
    assert si.call("xQueueGenericSend", QUEUE, src + 8, 0, 0) == 0
    assert si.call("xQueueGenericReceive", QUEUE, dest, 0, 1) == 1
    assert si.read(dest, "I") == (10,)
    assert si.call("uxQueueMessagesWaiting", QUEUE) == 2
    assert si.call("xQueueGenericReceive", QUEUE, dest, 0, 0) == 1
    assert si.call("xQueueGenericSend", QUEUE, src + 8, 0, 0) == 1
    for expected in (11, 12):
        assert si.call("xQueueGenericReceive", QUEUE, dest, 0, 0) == 1
        assert si.read(dest, "I") == (expected,)
    assert si.call("xQueueGenericReceive", QUEUE, dest, 0, 0) == 0


def test_owner_and_nested_lock(si):
    _, other, owner = seed_scheduler(si, (0, 2, 6))
    si.call("os_mutex_create", QUEUE)
    for depth in (1, 2, 3):
        assert si.call("os_mutex_pend", QUEUE, 0) == 0
        assert si.read(QUEUE + RECURSION, "I") == (depth,)
        assert si.read(owner + field("Task.mutexes"), "I") == (1,)
    si.write(RUNNING, "I", other)
    assert si.call("os_mutex_post", QUEUE) == 0
    assert si.read(QUEUE + RECURSION, "I") == (3,)
    si.cpu.set_reg("icfg", 0x100)
    assert si.call("os_mutex_post", QUEUE) == 3
    si.cpu.set_reg("icfg", 0x300)
    assert si.read(QUEUE + RECURSION, "I") == (3,)
    si.write(RUNNING, "I", owner)
    for depth in (2, 1, 0):
        si.call("os_mutex_post", QUEUE)
        assert si.read(QUEUE + RECURSION, "I") == (depth,)
        assert si.read(owner + field("Task.mutexes"), "I") == (int(bool(depth)),)


def test_priority_inheritance(elf):
    si = Contexts(elf=elf)
    si.prepare((0, 1, 7))
    _, owner, high = si.tasks
    assert si.start() == high
    si.invoke("os_mutex_create", QUEUE)
    assert si.invoke("os_time_dly", 1) == owner
    si.invoke("os_mutex_pend", QUEUE, 0)
    assert si.tick() == high
    assert si.invoke("os_mutex_pend", QUEUE, 0) == owner
    assert si.read(owner + field("Task.priority"), "I") == (7,)
    assert list(members(si, at("pxReadyTasksLists", "[7]"))) == [owner]
    assert list(members(si, QUEUE + RECEIVERS)) == [high]
    assert si.invoke("os_mutex_post", QUEUE) == high
    assert si.read(owner + field("Task.priority"), "I") == (1,)
    assert list(members(si, at("pxReadyTasksLists", "[7]"))) == [high]
    assert list(members(si, at("pxReadyTasksLists", "[1]"))) == [owner]
    assert si.read(QUEUE + field("Queue.holder"), "I") == (high,)
