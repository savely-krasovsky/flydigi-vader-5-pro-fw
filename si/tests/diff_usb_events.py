"""Dispatch SD and OTG events through task creation and the stop handshake."""

from itertools import product

from board import CONTROLLER
from diff_device import HANDLE
from diff_endpoint import STATE
from diff_mass import MASS
from diff_usb import UsbCallbacks
from diff_usb_irq import IRQ, IrqPair
from kernel import READY, RUNNING, SCHEDULER_WINDOWS, members
from machine import RETURN, VECTORS, require
from media import MASS_LOCK, STORAGE, Media

EVENT, PORT, MESSAGE = 0x19080, 0x190c0, 0x19200
OTG, SD0, SD1 = 0x4f544700, 0x53443000, 0x53443100
EVENT_NAME, WORKER_NAME = 0x190e0, 0x190f0


def dispatch(pair, source, code, name=b"s:0", kind=4):
    for cpu in pair.both:
        cpu.write(PORT, "4s", name)
        cpu.write(EVENT, "B3xIB3xI", kind, source, code, PORT)
    pair.call("usb_device_dispatch", 0x1E01C54, EVENT, 0, budget=100000)


def compare_media(elf, app):
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STORAGE, 64), (HANDLE, 128),
                                     (STATE, 128), *SCHEDULER_WINDOWS), Media)
    pair.call("mutex_create", 0x21C2, MASS_LOCK)
    for source, code, present in product((SD0, SD1), (0, 1, 2), (True, False)):
        for cpu in pair.both:
            cpu.present = present
        dispatch(pair, source, code)
        if code == 0:
            name = b"sd1" if source == SD1 else b"sd0"
            require(pair.factory.events[-1] == ("open", name, 0), "Selected SD device")
    return pair.results()


def acknowledge(cpu, worker):
    """Run the queued stop command on a separate stack before the wait."""
    core = cpu.cpu
    saved = list(core.r)
    sp, ret, psr = (core.get_reg(reg) for reg in ("sp", "rets", "psr"))
    sem = saved[0]
    wait = core.pc
    owner, = cpu.read(RUNNING, "I")
    cpu.write(RUNNING, "I", worker)
    delay = cpu.symbols.get("task_delay", 0x1908)
    core.set_reg("sp", 0x21000)
    core.set_reg("rets", RETURN)
    core.pc = cpu.symbols.get("mass_task", 0x1E00FBE)
    cpu.resume(core.pc, 40000, (delay, delay+0x2000000))
    require(core.r[0] == 10000 and cpu.read(sem+56, "I") == (1,), "Mass worker stop")
    cpu.events.append(("stopped", sem))
    cpu.write(RUNNING, "I", owner)
    core.set_reg("sp", sp)
    core.set_reg("rets", ret)
    core.set_reg("psr", psr)
    for i, value in enumerate(saved):
        core.set_reg(i, value)
    core.pc = wait
    core.add_breakpoint(ret)
    cpu.resume(wait, 10000, (ret,))
    core.del_breakpoint(ret)
    core.set_reg("rets", ret)
    require(cpu.read(sem+56, "I") == (0,), "Acknowledge mass worker stop")


class OtgPair(IrqPair):
    def check(self, name):
        if name == "usb_device_dispatch" and self.factory.read(MASS+4, "B") == (1,):
            # Both HID-only and storage connections create a priority 3
            # worker. Its saved frame starts with the entry point for RTI.
            ready = READY + 3 * 20
            task, = members(self.factory, ready)
            frame, = self.factory.read(task, "I")
            entry = self.bind_pointer(self.factory.physical(frame), 0x1E00FBE, "mass_task")
            for cpu, pc in zip(self.both, entry, strict=True):
                require(list(members(cpu, ready)) == [task] and
                        cpu.load(task+8, 8) == b"usb_msd\0" and
                        cpu.read(task, "I") == (frame,) and cpu.read(frame, "I") == (pc,),
                        "Mass worker startup context")
            storage, = self.factory.read(MASS, "I")
            if storage:
                self.bind_pointer(self.factory.physical(storage+56), 0x1E00E36, "mass_wake")
        super().check(name)


def compare(elf, app):
    pair = OtgPair(elf, app, install=False)
    for cpu in pair.both:
        cpu.write(WORKER_NAME, "8s", b"usb_msd")
        cpu.write(EVENT_NAME, "12s", b"sys_event")

        def set_clock(name, rate, *_, c=cpu):
            c.events.append(("clock", c.load(name, c.strlen(name)), rate))
        cpu.hook(cpu.symbols.get("clock_set", 0x1E2F008), set_clock)
    pair.call("mailbox_init", 0x279C)
    pair.call("task_launch", 0x1E29986, 0x1DF0800, EVENT_NAME, budget=40000)
    owner = pair.call("task_find", 0x14EA, EVENT_NAME, result=True)
    require(owner, "System event dispatcher")
    for cpu in pair.both:
        cpu.write(RUNNING, "I", owner)
    dispatch(pair, OTG, 2, kind=1)
    dispatch(pair, OTG, 2, name=b"h:0")
    dispatch(pair, 0, 0)
    dispatch(pair, OTG, 2)
    require(pair.factory.events == [("clock", b"sys", 192000000)], "USB clock")
    require(pair.factory.read(MASS, "IB") == (0, 1), "HID-only worker without storage")
    for cpu in pair.both:
        require(cpu.read(VECTORS+IRQ*4, "I") == (cpu.symbols.get("usb_irq", 0x1E0210E),),
                "OTG interrupt installation")
    task = pair.call("task_find", 0x14EA, WORKER_NAME, result=True)
    require(task, "Mass storage task")
    # SI passes the device as a variadic argument but posts a single
    # command word. Verify the optional payload slot is untouched.
    for cpu in pair.both:
        cpu.write(MESSAGE + 8, "I", 0x5a5a5a5a)
    pair.call("mass_wake", 0x1E00E36, STORAGE)
    for cpu in pair.both:
        cpu.write(RUNNING, "I", task)
    pair.call("application_wait", 0x206C, MESSAGE, result=True)
    for cpu in pair.both:
        require(cpu.read(MESSAGE, "III") == (0x100000, 129, 0x5a5a5a5a),
                "One-word receive notification")
    for count in range(1, 9):
        words = tuple(range(1, count+1))
        pair.call("task_post_user", 0x17B0, WORKER_NAME, count, *words, result=True)
        pair.call("application_wait", 0x206C, MESSAGE, result=True, budget=30000)
        for cpu in pair.both:
            require(cpu.read(MESSAGE+4, f"{count}I") == words, "Variadic queue arguments")
    # The mass worker accepts a sixteen-word task frame, including type.
    for count in (12, 15):
        words = tuple(range(1, count + 1))
        for cpu in pair.both:
            cpu.store(MESSAGE, b"\xa5" * 68)
            cpu.write(MESSAGE + 80, f"{count}I", *words)
        require(pair.call("task_post", 0x259E, WORKER_NAME, 0x100000, count, MESSAGE + 80,
                          result=True) == 0, "Post a mass-storage task frame")
        require(pair.call("application_wait", 0x206C, MESSAGE, result=True, budget=30000) == 13,
                "Receive a mass-storage task frame")
        for cpu in pair.both:
            require(cpu.read(MESSAGE, f"{count + 2}I") == (0x100000, *words, 0xa5a5a5a5),
                    "Mass inbox extent")
    for cpu in pair.both:
        cpu.write(RUNNING, "I", owner)
        wait = cpu.symbols.get("semaphore_wait", 0x2442)
        cpu.hook(wait, lambda *_, c=cpu: acknowledge(c, task))
    dispatch(pair, OTG, 1)
    require(any(ev[0] == "stopped" for ev in pair.factory.events), "OTG shutdown handshake")
    require(pair.factory.read(CONTROLLER+232, "B") == (0,), "USB stopped")
    require(not pair.call("task_find", 0x14EA, WORKER_NAME, result=True), "Worker still running")

    # Retain a storage interface from an earlier class configuration.
    # The same HID connect now installs the worker's wake callback.
    pair.call("mass_start", 0x1E01886, result=True, budget=30000)
    storage, = pair.factory.read(MASS, "I")
    require(storage and not pair.factory.read(storage+56, "I")[0], "Fresh storage interface")
    dispatch(pair, OTG, 2)
    for cpu in pair.both:
        require(cpu.read(MASS, "IB") == (storage, 1), "Storage worker active")
        require(cpu.read(storage+56, "I") == (cpu.symbols.get("mass_wake", 0x1E00E36),),
                "Storage wake callback")
    require(pair.call("task_find", 0x14EA, WORKER_NAME, result=True), "Storage task")

    # With a storage interface and a running worker, the dispatcher
    # requests shutdown on both sides of port release. Observe the two
    # calls independently of the worker's acknowledgement.
    def shutdown(cpu):
        interface, running = cpu.read(MASS, "IB")
        if interface:
            require(cpu.read(interface + 56, "I") == (0,), "Clear the wake callback first")
        cpu.events.append(("shutdown", interface, running))
        return 0

    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("mass_shutdown", 0x1E01BDE), lambda *_, cpu=cpu: shutdown(cpu))
    dispatch(pair, OTG, 1)
    for cpu in pair.both:
        calls = [event for event in cpu.events if event[0] == "shutdown"]
        require(calls == [("shutdown", storage, 1), ("shutdown", 0, 0)], "OTG release order")
    return pair.results()
