"""Isolate the inlined controller startup stages at their real call boundaries."""

from addresses import at, field
from kernel import RUNNING
from machine import RETURN, require

GROUP = at("controller_workers")
WORKERS = "controller_start", "controller_stop", "controller_wait", "controller_wake"


def initial_workers(machine):
    # WorkerGroup is initialized data. The four targets move with the
    # executable, but the list head and callback slots stay at fixed offsets.
    callbacks = tuple(machine.symbols[name] for name in WORKERS)
    require(machine.read(GROUP, "6I") == (0, 0, *callbacks), "Initial controller workers")
    return callbacks


def install_transport(cpu, table, callback):
    """Both images use the H4 send slot, each under its own field name."""
    slot = "HciTransport.write" if cpu.image.is_reference else "hci_transport_t.send_packet"
    cpu.write(at("hci_transport"), "I", table)
    cpu.write(table + cpu.image.field(slot), "I", callback)


def check_transport(pair):
    """Validate the H4 interface before registering its RAM pointer."""
    symbols = pair.rebuilt.symbols
    linked = pair.bind_pointer(at("hci_transport"), "h4_controller").linked
    slots = ("h4_name", "h4_init", "h4_open", "h4_close", "hci_set_sender",
             "h4_can_send", "h4_write")
    original = pair.factory.read(at("h4_controller"), "10I")
    require(original == (*(at(name) for name in slots), 0, 0, 0), "Factory H4 transport")
    actual = pair.rebuilt.read(linked, "10I")
    require(actual == (*(symbols[name] for name in slots), 0, 0, 0), "H4 transport callbacks")
    require(pair.factory.load(original[0], 14) == pair.rebuilt.load(actual[0], 14) ==
            b"H4_Controller\0", "H4 transport name")

    return linked


def bind_workers(pair):
    for cpu in pair.both:
        initial_workers(cpu)
    for name in WORKERS:
        pair.bind_pointer(at("controller_workers", name.removeprefix("controller_")), name)
    pair.bind_pointer(at("send_packet"), "controller_receive")
    pair.bind_pointer(at("hci_controller", "worker.name"), "hci_worker_name")
    pair.bind_pointer(at("hci_controller", "worker.run"), "controller_process")


def bind_controller_entry(pair):
    task, = pair.factory.read(RUNNING, "I")
    require(pair.factory.load(task + field("Task.name"), 9) == b"btctrler\0",
            "Controller task selected")
    top, = pair.factory.read(task, "I")
    require(pair.factory.read(top, "I") == (at("controller_task"),),
            "Initial controller task entry")
    pair.bind_pointer(pair.factory.physical(top), "controller_task")


def prepare_controller(machine, *, layers=False):
    """Skip RF calibration and stop before the pools or the mailbox wait.

    Both images enter the controller task. Full calibration and task execution
    are covered separately by the radio and controller task tests.
    """
    callbacks = initial_workers(machine)
    core = machine.cpu
    core.pc = machine.symbols["controller_task"]
    core.set_reg("sp", machine.call_stack)
    core.set_reg("rets", RETURN)
    machine.events.clear()
    machine.terminated = False

    def stop_before(symbol):
        address = machine.symbols[symbol]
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

    stop_before("radio_start")
    core.pc = core.get_reg("rets")
    stop_before("controller_start")
    require(core.get_reg("r0") == machine.symbols["workers_run"] and
            core.get_reg("r1") == 0, "First worker start arguments")
    if layers:
        stop_before("task_wait")
    else:
        stop_before("bulk_start")
    # The HCI worker registers first. The LE worker joins it during le_start.
    first = machine.at(at("hci_controller", "worker"))
    last = machine.at(at("le_layer", "worker")) if layers else first
    require(machine.read(GROUP, "6I") == (first, last, *callbacks),
            "Registered controller workers")
