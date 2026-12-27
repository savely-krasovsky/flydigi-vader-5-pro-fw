"""Isolate the inlined controller startup stages at their real call boundaries."""

from machine import RETURN, require

GROUP = 0x4D40
H4 = 0x1E17BE8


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


def check_transport(pair):
    """Validate the H4 interface before registering its RAM pointer."""
    symbols = pair.rebuilt.symbols
    linked = pair.bind_pointer(0xE570, H4, "h4_controller").linked
    slots = ("h4_name", "h4_init", "h4_open", "h4_close", "hci_set_sender",
             "h4_can_send", "h4_write")
    original = pair.factory.read(H4, "10I")
    require(original == (0x1E16467, 0x1E1815A, 0x1E1815C, 0x1E18160, 0x1E18164,
                         0x1E1816E, 0x1E18172, 0, 0, 0), "Factory H4 transport")
    actual = pair.rebuilt.read(linked, "10I")
    require(actual == (*(symbols[name] for name in slots), 0, 0, 0), "H4 transport callbacks")
    if not pair.relocated:
        require(actual == original, "H4 transport layout")
    require(pair.factory.load(original[0], 14) == pair.rebuilt.load(actual[0], 14) ==
            b"H4_Controller\0", "H4 transport name")

    return linked


def bind_workers(pair):
    callbacks = zip(*(initial_workers(cpu) for cpu in pair.both), strict=True)
    for i, (original, linked) in enumerate(callbacks):
        pair.bind_pointer(GROUP+8+4*i, original, linked)
    pair.bind_pointer(0xE578, 0x1E181D8, "controller_receive")
    pair.bind_pointer(0xE5A0, 0x1E16475, "hci_worker_name")
    pair.bind_pointer(0xE5A4, 0x1E182A2, "controller_process")


def bind_controller_entry(pair):
    from kernel import RUNNING

    task, = pair.factory.read(RUNNING, "I")
    require(pair.factory.load(task+8, 9) == b"btctrler\0", "Controller task selected")
    top, = pair.factory.read(task, "I")
    require(pair.factory.read(top, "I") == (0x1E18032,), "Initial controller task entry")
    pair.bind_pointer(pair.factory.physical(top), 0x1E18032, "controller_task")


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
