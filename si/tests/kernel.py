"""Working RAM for tasks, queues and their wired-in scheduler globals."""

from addresses import at, field, size

LIST = 0x18200
ITEMS = LIST + 20
QUEUE = 0x18400
STORAGE = 0x18500
LOCK_DEPTH = at("lock_depth")


def check_assert_halt(machine):
    """Verify the caller's guard statically and execute the actual fatal path."""
    from pi32v2_emu.encoding import TABLE

    from factory_code import branch_target
    from machine import OK, require

    core = machine.cpu
    guard = core.get_reg("rets")
    kind, size = core.decode(guard)
    require(size == 2 and TABLE[kind]["syntax"] == "goto {n}" and
            branch_target(guard, TABLE[kind], core.peek(guard, size)) == guard,
            "Assertion return guard")
    require(machine.read(LOCK_DEPTH, "I") == (0,) and core.get_reg("icfg") == 0x300,
            "Assertion entered unlocked")
    core.del_breakpoint(core.pc)
    require(machine.run(64) == 64 and core.status == OK, "Fatal assertion")
    spin = core.pc
    require(spin != guard and core.step() == 1 and core.pc == spin and
            machine.read(LOCK_DEPTH, "I") == (1,) and core.get_reg("icfg") == 0x100,
            "Assertion halted under interrupt lock")


def members(machine, address):
    """Check both directions and membership before yielding the owners."""
    address = machine.at(address)
    count, cursor, key, first, last = machine.read(address, "5I")
    end = address + field("TaskList.end")
    if count > 64 or key != 0xFFFFFFFF:
        raise AssertionError("Invalid list header")
    links = [end]
    current = first
    for _ in range(count):
        _, following, previous, task, container = machine.read(current, "5I")
        if current in links or previous != links[-1] or container != address:
            raise AssertionError("Broken task links")
        yield task
        links.append(current)
        current = following
    if current != end or last != links[-1] or cursor not in links:
        raise AssertionError("List did not end at sentinel")


SCHEDULER = at("uxCurrentNumberOfTasks")
RUNNING = at("CurrentTCB")
MASK = at("uxTopReadyPriority")
DEPTH = at("uxSchedulerSuspended")
DEADLINE = at("xNextTaskUnblockTime")
TICKS = at("xTickCount")
YIELD = at("xYieldPending")
WRAPS = at("xNumOfOverflows")
SELECTED = at("highCurrentTCB")

READY = at("pxReadyTasksLists")
DELAYS = at("xDelayedTaskList1")
OVERFLOW = at("xDelayedTaskList2")
PENDING_READY = at("xPendingReadyList")
SUSPENDED = at("xSuspendedTaskList")
DELAYED = at("pxDelayedTaskList")
TASKS = 0x18800
TIMER = 0x18C00
MAX = 0xFFFFFFFF

READY_LISTS = tuple(READY + offset for offset in
                    range(0, size("pxReadyTasksLists"), size("TaskList")))
TASK_LISTS = (*READY_LISTS, DELAYS, OVERFLOW, PENDING_READY,
              at("xTasksWaitingTermination"), SUSPENDED)

# A different tasks.o can place each private variable independently.
SCHEDULER_DATA = tuple((at(name), size(name)) for name in (
    "uxCurrentNumberOfTasks", "CurrentTCB", "xSchedulerRunning", "uxTaskNumber",
    "uxTopReadyPriority", "uxDeletedTasksWaitingCleanUp", "uxSchedulerSuspended",
    "xNextTaskUnblockTime", "xTickCount", "xYieldPending", "uxPendedTicks",
    "xNumOfOverflows", "highCurrentTCB", "xIdleTaskHandle",
))
LIST_STORAGE = ("pxReadyTasksLists", "xDelayedTaskList1", "xDelayedTaskList2",
                "xPendingReadyList", "xTasksWaitingTermination", "xSuspendedTaskList",
                "pxDelayedTaskList", "pxOverflowDelayedTaskList")
KERNEL_LISTS = ("mailboxes", *LIST_STORAGE)
LIST_WINDOWS = tuple((at(name), size(name)) for name in LIST_STORAGE)
SCHEDULER_RAM = SCHEDULER_DATA + LIST_WINDOWS
SCHEDULER_WINDOWS = (*SCHEDULER_RAM, (TASKS, 1024), (TIMER, 32))


def clear_scheduler(machine):
    for address, length in SCHEDULER_DATA:
        machine.store(address, bytes(length))


def empty(machine, address):
    end = address + field("TaskList.end")
    machine.write(address, "5I", 0, end, MAX, end, end)


def seed_scheduler(machine, priorities=(0, 3), *, now=0):
    """Start with valid ready lists, one running task and no timer events."""
    machine.cpu.set_reg("icfg", 0x300)
    machine.cpu.set_reg("swi_pending", 0)
    machine.write(LOCK_DEPTH, "I", 0)
    clear_scheduler(machine)
    for queue in TASK_LISTS:
        empty(machine, queue)
    machine.write(DELAYED, "I", DELAYS)
    machine.write(at("pxOverflowDelayedTaskList"), "I", OVERFLOW)
    mask = 0
    tasks = []
    for i, priority in enumerate(priorities):
        task = TASKS + size("Task") * i
        tasks.append(task)
        machine.cpu.poke(task, bytes(size("Task")))
        machine.write(task + field("Task.name"), "12s", f"thread{i}".encode())
        machine.write(task + field("Task.priority"), "I", priority)
        machine.write(task + field("Task.base_priority"), "I", priority)
        machine.write(task + field("Task.event"), "I8xI", 8 - priority, task)
        mask |= 1 << priority
        queue = READY_LISTS[priority]
        end = queue + field("TaskList.end")
        count, _, _, _, last = machine.read(queue, "5I")
        node = task + field("Task.state")
        machine.write(node, "5I", 0, end, last, task, queue)
        machine.write(last + field("ListLink.next"), "I", node)
        machine.write(end + field("ListLink.previous"), "I", node)
        machine.write(queue, "I", count + 1)
    machine.write(SCHEDULER, "I", len(tasks))
    machine.write(RUNNING, "I", tasks[-1])
    machine.write(at("xSchedulerRunning"), "I", 1)
    machine.write(MASK, "I", mask)
    machine.write(DEADLINE, "I", MAX)
    machine.write(TICKS, "I", now)
    return tasks


def switch(machine):
    """Acknowledge the software request at the context-switch boundary."""
    if machine.cpu.get_reg("swi_pending") & 1:
        selected, = machine.read(SELECTED, "I")
        machine.write(RUNNING, "I", selected)
        machine.cpu.set_reg("swi_pending", 0)
