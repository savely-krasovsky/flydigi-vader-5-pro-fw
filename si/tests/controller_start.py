"""Isolate the inlined controller startup stages at their real call boundaries."""

from machine import RETURN, require

GROUP = 0x4D40


def initial_workers(machine):
    # WorkerGroup is initialized data. The four targets move with the
    # executable, but the list head and callback slots stay at fixed offsets.
    callbacks = (0x1E18126, 0x1E1812A, 0x1E1812E, 0x1E1813C)
    if machine.symbols:
        require(machine.symbols["controller_workers"] == GROUP, "Worker group address")
        names = "controller_start", "controller_stop", "controller_wait", "controller_wake"
        callbacks = tuple(machine.symbols[name] for name in names)
    require(machine.read(GROUP, "6I") == (0, 0, *callbacks), "Initial controller workers")
    return callbacks


def prepare_controller(machine, *, layers=False):
    """Skip RF calibration and stop before the pools or the mailbox wait.

    Both images enter the controller task. Full calibration and task execution
    are covered separately by the radio and controller task tests.
    """
    callbacks = initial_workers(machine)
    core = machine.cpu
    core.pc = machine.symbols.get("controller_task", 0x1E18032)
    core.set_reg("sp", machine.call_stack)
    core.set_reg("rets", RETURN)
    machine.events.clear()
    machine.terminated = False

    def stop_before(symbol, original):
        address = machine.symbols.get(symbol, original)
        stops = (address, address+0x2000000) if address < 0x200000 else (address,)
        for pc in stops:
            core.add_breakpoint(pc)
        try:
            machine.resume(core.pc, 100000, stops)
            require(core.pc in stops, f"Controller startup did not reach {symbol}")
        finally:
            for pc in stops:
                if pc not in machine.hooks:
                    core.del_breakpoint(pc)

    stop_before("radio_start", 0x1E16D90)
    core.pc = core.get_reg("rets")
    stop_before("controller_start", callbacks[0])
    require(core.get_reg("r0") == machine.symbols.get("workers_run", 0x1E0EE76) and
            core.get_reg("r1") == 0, "First worker start arguments")
    if layers:
        stop_before("task_wait", 0x2646)
    else:
        stop_before("bulk_start", 0x1E1F90C)
    # The HCI worker registers first. The LE worker joins it during le_start.
    require(machine.read(GROUP, "6I") == (0xE594, 0xEFB4 if layers else 0xE594, *callbacks),
            "Registered controller workers")
