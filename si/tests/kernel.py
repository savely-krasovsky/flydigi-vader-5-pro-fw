"""Working RAM for tasks, queues and their wired-in scheduler globals."""

LIST = 0x18200
ITEMS = LIST + 20
QUEUE = 0x18400
STORAGE = 0x18500
LOCK_DEPTH = 0x11964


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
    count, cursor, key, first, last = machine.read(address, "5I")
    end = address + 8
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


SCHEDULER = 0x28E4
RUNNING = 0x28E8
MASK = 0x28F4
DEPTH = 0x28FC
DEADLINE = 0x2900
TICKS = 0x2904
YIELD = 0x2908
DEFERRED = 0x290C
WRAPS = 0x2910
SELECTED = 0x2914

READY = 0x1169C
DELAYS = READY + 8 * 20
PENDING_READY = DELAYS + 40
SUSPENDED = 0x1178C
DELAYED = 0x117A0
TASKS = 0x18800
TIMER = 0x18C00
MAX = 0xFFFFFFFF

SCHEDULER_WINDOWS = ((SCHEDULER, 52), (READY, 268), (TASKS, 1024), (TIMER, 32))


def empty(machine, address):
    end = address + 8
    machine.write(address, "5I", 0, end, MAX, end, end)


def seed_scheduler(machine, priorities=(0, 3), *, now=0):
    """Start with valid ready lists, one running task and no timer events."""
    machine.cpu.set_reg("icfg", 0x300)
    machine.cpu.set_reg("swi_pending", 0)
    machine.write(LOCK_DEPTH, "I", 0)
    machine.cpu.poke(SCHEDULER, bytes(52))
    for addr in range(READY, DELAYED, 20):
        empty(machine, addr)
    machine.write(DELAYED, "II", DELAYS, DELAYS + 20)
    mask = 0
    tasks = []
    for i, priority in enumerate(priorities):
        task = TASKS + 92 * i
        tasks.append(task)
        machine.cpu.poke(task, bytes(92))
        machine.write(task + 8, "12s", f"thread{i}".encode())
        machine.write(task + 60, "I", priority)
        machine.write(task + 76, "I", priority)
        machine.write(task + 40, "I8xI", 8 - priority, task)
        mask |= 1 << priority
        queue = READY + 20 * priority
        count, _, _, _, last = machine.read(queue, "5I")
        node = task + 20
        machine.write(node, "5I", 0, queue + 8, last, task, queue)
        machine.write(last + 4, "I", node)
        machine.write(queue + 16, "I", node)
        machine.write(queue, "I", count + 1)
    machine.write(SCHEDULER, "3I", len(tasks), tasks[-1], 1)
    machine.write(MASK, "I", mask)
    machine.write(DEADLINE, "II", MAX, now)
    return tasks


def switch(machine):
    """Acknowledge the software request at the context-switch boundary."""
    if machine.cpu.get_reg("swi_pending") & 1:
        selected, = machine.read(SELECTED, "I")
        machine.write(RUNNING, "I", selected)
        machine.cpu.set_reg("swi_pending", 0)
