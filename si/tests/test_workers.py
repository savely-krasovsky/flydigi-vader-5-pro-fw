"""Controller task notification and its two-pass name checksum."""

from binascii import crc_hqx

from addresses import at, field
from storage import Storage

GROUP, WORKER = at("controller_workers"), at("hci_controller", "worker")
NAME, MESSAGE = 0x18000, 0x18020
RUN = 0x1DFE010


def test_registration(elf):
    si = Storage(elf=elf, seed=False)
    si.start_stacks()
    si.call("mailbox_init")
    si.call("task_create", 0x1DF0000, 0, si.symbols["controller_name"])
    si.write(GROUP, "II", GROUP, GROUP)
    name = b"hci_controller"
    si.store(NAME, name+b"\0")
    first = crc_hqx(name, 0)
    second = crc_hqx(b"\0"+name[:0:-1], 0)
    assert si.call("worker_name_id", NAME) == first | second << 16
    assert si.call("worker_register", WORKER, NAME, RUN, GROUP) == 0
    assert si.read(GROUP, "II") == (WORKER, WORKER)
    si.hook(RUN, lambda worker, *_: si.write(worker + field("Worker.ready"), "BB", 0, 5))
    si.call("worker_wake", WORKER)
    assert si.read(at("controller_pending"), "B") == (1,)
    assert si.call("task_wait", MESSAGE) == 13
    assert si.read(MESSAGE, "I") == (255,)
    si.call("workers_run", GROUP)
    assert si.read(at("controller_pending"), "B") == (0,)
    assert si.read(at("hci_controller", "worker.ready"), "BB") == (0, 5)
    assert si.call("worker_remove", WORKER) == 0
    assert si.read(GROUP, "II") == (GROUP, GROUP)
