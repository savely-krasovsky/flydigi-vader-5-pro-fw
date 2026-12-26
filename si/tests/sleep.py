"""Invoke the scheduler's low-power callbacks through its registered client."""

from context import Contexts
from memory import BASE
from machine import require

POWER = 0x11520
SYSTEM = POWER + 12
CLIENT = 0x1196C
TIMERS = 0x2970
USB_IDLE = 0x7310 + 236


class Sleep(Contexts):
    def register(self):
        self.start_stacks()
        self.write(SYSTEM, "2I", SYSTEM, SYSTEM)
        self.call(self.symbols.get("sleep_register", 0x1E2ECD4))
        task, = self.read(CLIENT, "I")
        require(task and self.read(SYSTEM, "2I") == (task, task), "Low power client")
        nxt, prev, arg, ops = self.read(task, "4I")
        require((nxt, prev, arg) == (SYSTEM, SYSTEM, 0), "Low power client links")
        require(ops == self.symbols.get("tick_ops", 0x1E2ED08), "Low power callback table")
        return ops


PMU_CONTROL = 0x1E3E00
IRQ_CLIENTS, IRQ_SYSTEM = 34, 35


class LowPower(Sleep):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs[PMU_CONTROL] = 0
        self.status = None

    def start_timers(self, enabled=True):
        from machine import RETURN, VECTORS
        self.start_stacks()
        self.write(POWER + 48, "B", 4 if enabled else 0)
        self.write(POWER + 328, "I", 32768)
        if self.tracing:
            # The factory inlines these steps in hardware setup.
            self.hook(0x1E2C2B8, lambda *_: self.cpu.set_reg("rets", RETURN))
            self.cpu.set_reg(4, PMU_CONTROL)
            self.cpu.set_reg(8, POWER)
            self.call(0x1E2C254)
            self.cpu.del_breakpoint(0x1E2C2B8)
            del self.hooks[0x1E2C2B8]
        else:
            self.call("sleep_timer_start")
        for line, name, target in ((IRQ_CLIENTS, "sleep_clients_irq", 0x1E0D938),
                                   (IRQ_SYSTEM, "sleep_system_irq", 0x1E0D992)):
            require(self.read(VECTORS + 4 * line, "I") == (self.symbols.get(name, target),),
                    "PMU vector")
        require(bool(self.read(CLIENT, "I")[0]) == enabled, "System client registration")

    def p33_access(self, op, address, value):
        super().p33_access(op, address, value)
        if address == 0x58 and op == 0x80 and self.status is not None:
            self.p33.regs[0x58] = next(self.status, 0x80)


def peripheral_registers():
    yield from range(0x1E1900, 0x1E1914, 4)
    yield from range(0x1E1920, 0x1E192C, 4)
    for port in range(0x1E5008, 0x1E5100, 64):
        yield from range(port, port + 16, 4)
    yield from (0x1E5100, 0x1E1800, 0x1E1804, 0x1E5104, 0x1E3100)
    yield from range(0x1E19DC, 0x1E19EC, 4)
    yield from (0x1E3C00, 0x1E3C04, 0x1E5300, 0x1E3600)


class Peripherals(LowPower):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update(dict.fromkeys(peripheral_registers(), 0))
        self.io = []

    def mmio(self, address, width, write, value):
        # Cross-page stack accesses are routed through this callback too.
        if not BASE <= address < BASE + 0x30000:
            self.io.append((address, width, write, value))
        return super().mmio(address, width, write, value)
