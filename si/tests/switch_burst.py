"""Assert real device lines during a scheduled PI32v2 context switch."""

from struct import Struct

from addresses import field
from board import RX, TX, controller, packet
from bus import ADDRESS, COUNT, DMA_IRQ, PENDING, SPI
from context import SWITCH, TICK
from kernel import RUNNING, SELECTED
from machine import VECTORS, require
from memory import PAGE, STACK_GUARD, TABLE
from p33 import WRITE
from test_diff_le_rx import RX_IRQ

# RETI, RETS, PSR and all sixteen general registers in the context_irq frame.
FRAME = Struct("<19I")


def stop(machine, entry):
    cpu = machine.cpu
    cpu.add_breakpoint(entry)
    try:
        require(machine.resume(cpu.pc, 100000, (entry,)) == entry, "Missing switch boundary")
    finally:
        cpu.del_breakpoint(entry)


def pending_during_switch(machine, sample, early):
    """Overlap a Main request and an LE reception with the scheduler tick."""
    cpu = machine.cpu

    def context():
        return (cpu.get_reg("reti"), cpu.get_reg("rets"), cpu.get_reg("psr"), *cpu.r)

    def arrive(line, priority):
        entry, = machine.read(VECTORS+line*4, "I")
        previous = cpu.get_reg("irq_entries")
        stop(machine, entry)
        if line != SWITCH:
            cpu.irq_line(line, 0)
        require(cpu.get_reg("irq_entries") == previous+1 and
                cpu.get_reg("icfg") == 0x200 | 1 << priority and
                cpu.get_reg("sp") == cpu.get_reg("ssp") == machine.irq_stack_top,
                f"IRQ {line} entry")
        for guard in (STACK_GUARD, machine.irq_stack_top):
            require(machine.load(guard, 16) == b"\x5a"*16, "Interrupt stack guard")
        return context()

    def assert_lines():
        machine.regs[20] = 1 << 8
        machine.regs[SPI] |= PENDING
        for line in (TICK, RX_IRQ, DMA_IRQ):
            cpu.irq_line(line, 1)

    def frame(pointer):
        return FRAME.unpack(machine.load(pointer, FRAME.size))

    machine.spi_select(True)
    require(machine.regs[ADDRESS] == machine.at(RX) and machine.regs[COUNT] == 32,
            "SPI request armed")
    machine.store(RX, packet(0x24, sample))
    outgoing = arrive(SWITCH, 0)
    old, = machine.read(RUNNING, "I")
    new, = machine.read(SELECTED, "I")
    saved = cpu.get_reg("usp")-FRAME.size
    restored, = machine.read(new, "I")
    incoming = frame(restored)
    require(old != new and cpu.get_reg("swi_pending") == 1, "Pending task switch")

    # Half the arrivals precede the first instruction of the SWI. The
    # other half follow the USP save and precede the MMU page transfers.
    if early:
        assert_lines()
    stop(machine, machine.symbols["stack_switch"])
    require(cpu.get_reg("icfg") == 1 and machine.read(old, "I") == (saved,) and
            frame(saved) == outgoing, "Register file on outgoing task stack")
    if not early:
        assert_lines()

    # IRQ entry closes ICFG bit 8. STI sets only bit 9, so the pending
    # lines wait for RTI. All three run before the restored task executes.
    for line, priority in ((DMA_IRQ, 3), (RX_IRQ, 2), (TICK, 1), (SWITCH, 0)):
        require(arrive(line, priority) == incoming and cpu.get_reg("usp") == restored+FRAME.size,
                f"IRQ {line} clobbered task registers")
        require(cpu.get_reg("swi_pending") == int(line in (TICK, SWITCH)),
                "Controller wake requests the next switch")
        require(machine.read(RUNNING, "I") == (new,) and frame(saved) == outgoing,
                "Active task and suspended frame")
        base, = machine.read(new+field("Task.stack"), "I")
        require(machine.load(base+PAGE, 4) == b"\x5a"*4, "Incoming task stack guard")

    reply = machine.load(TX, 32)
    require(machine.regs[ADDRESS] == machine.at(TX) and machine.regs[COUNT] == 32 and
            reply == packet(0x24, reply[4:31]) and machine.load(controller("sample"), 24) == sample,
            "Interrupted SPI exchange")
    return old, new, reply


def guard_failure(machine):
    """Check the outgoing guard fault before the switch can transfer any pages."""
    class Reset(Exception):
        pass

    cpu, port = machine.cpu, machine.p33
    task, = machine.read(RUNNING, "I")
    base, = machine.read(task+field("Task.stack"), "I")
    guard = base+PAGE
    require(machine.load(guard, 4) == b"\x5a"*4, "Outgoing stack guard")
    table = machine.load(TABLE, 3072)
    entries = cpu.get_reg("irq_entries")
    previous = port.regs.get(0xA0, 0)
    require(not previous & 16, "Reset already active")
    begin = len(port.accesses)

    # Model one lost sentinel byte. Leave SP, the scheduler and handlers
    # intact, then let the running task request its own next switch.
    machine.write(guard, "B", 0)
    stop(machine, machine.symbols["stack_fault"])
    selected, = machine.read(SELECTED, "I")
    saved, = machine.read(task, "I")
    require(task != selected and saved >= guard+4 and cpu.get_reg("sp") == machine.irq_stack_top and
            cpu.get_reg("irq_entries") == entries+1, "Stack fault outside the next SWI")
    observe = port.observe

    def reset(op, address, value):
        observe(op, address, value)
        if op == WRITE and address == 0xA0 and value & 16:
            raise Reset

    port.observe = reset
    try:
        machine.resume(cpu.pc, 5000)
    except Reset:
        require(port.regs[0xA0] == previous | 16, "P33 reset mask")
    else:
        raise AssertionError("Missing stack fault reset")
    finally:
        port.observe = observe

    require(machine.load(TABLE, len(table)) == table and machine.read(RUNNING, "I") == (task,) and
            machine.read(SELECTED, "I") == (selected,) and cpu.get_reg("icfg") == 1 and
            cpu.get_reg("swi_pending") == 1, "Stack switch advanced during reset")
    return task, selected, port.accesses[begin:]
