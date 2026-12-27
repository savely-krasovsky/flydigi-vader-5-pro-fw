"""Assert real device lines during a scheduled PI32v2 context switch."""

from struct import Struct

from board import CONTROLLER, RX, TX, packet
from bus import ADDRESS, COUNT, DMA_IRQ, PENDING, SPI
from context import SWITCH, TICK
from diff_le_rx import RX_IRQ
from kernel import RUNNING, SELECTED
from machine import IRQ_STACK, VECTORS, require
from memory import PAGE, STACK_GUARD


# RETI, RETS, PSR and all sixteen general registers in the context_irq frame.
FRAME = Struct("<19I")


def pending_during_switch(machine, sample, early):
    """Overlap a Main request and an LE reception with the scheduler tick."""
    cpu = machine.cpu

    def stop(entry):
        cpu.add_breakpoint(entry)
        try:
            require(machine.resume(cpu.pc, 100000, (entry,)) == entry, "Missing switch boundary")
        finally:
            cpu.del_breakpoint(entry)

    def context():
        return (cpu.get_reg("reti"), cpu.get_reg("rets"), cpu.get_reg("psr"), *cpu.r)

    def arrive(line, priority):
        entry, = machine.read(VECTORS+line*4, "I")
        previous = cpu.get_reg("irq_entries")
        stop(entry)
        if line != SWITCH:
            cpu.irq_line(line, 0)
        require(cpu.get_reg("irq_entries") == previous+1 and
                cpu.get_reg("icfg") == 0x200 | 1 << priority and
                cpu.get_reg("sp") == cpu.get_reg("ssp") == IRQ_STACK, f"IRQ {line} entry")
        for guard in (STACK_GUARD, IRQ_STACK):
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
    require(machine.regs[ADDRESS] == RX and machine.regs[COUNT] == 32, "SPI request armed")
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
    stop(machine.symbols.get("stack_switch", 0x114A))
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
        base, = machine.read(new+64, "I")
        require(machine.load(base+PAGE, 4) == b"\x5a"*4, "Incoming task stack guard")

    reply = machine.load(TX, 32)
    require(machine.regs[ADDRESS] == TX and machine.regs[COUNT] == 32 and
            reply == packet(0x24, reply[4:31]) and machine.load(CONTROLLER+944, 24) == sample,
            "Interrupted SPI exchange")
    return old, new, reply
