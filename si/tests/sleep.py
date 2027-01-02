"""Invoke the scheduler's low-power callbacks through its registered client."""

from addresses import at
from app_stages import BOARD_POWER, SLEEP_TIMERS, call_stage
from board import controller
from context import Contexts
from machine import VECTORS, require
from memory import BASE

POWER = at("power")
SYSTEM = at("power", "system")
CLIENT = at("tick_client")
TIMERS = at("runtime", "timers")
USB_IDLE = controller("usb_idle")


class Sleep(Contexts):
    def register(self):
        self.start_stacks()
        self.write(SYSTEM, "2I", SYSTEM, SYSTEM)
        self.call("sleep_register")
        task, = self.read(CLIENT, "I")
        require(task and self.read(SYSTEM, "2I") == (task, task), "Low power client")
        nxt, prev, arg, ops = self.read(task, "4I")
        require((nxt, prev, arg) == (self.at(SYSTEM), self.at(SYSTEM), 0), "Low power client links")
        require(ops == self.symbols["tick_ops"], "Low power callback table")
        return ops


PMU_CONTROL = 0x1E3E00
IRQ_CLIENTS, IRQ_SYSTEM = 34, 35


class LowPower(Sleep):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs[PMU_CONTROL] = 0
        self.status = None

    def start_timers(self, enabled=True):
        self.start_stacks()
        self.write(at("power", "flags"), "B", 4 if enabled else 0)
        self.write(at("power", "frequency"), "I", 32768)
        self.cpu.set_reg(4, PMU_CONTROL)
        self.cpu.set_reg(8, self.at(POWER))
        call_stage(self, SLEEP_TIMERS, BOARD_POWER)
        for line, name in ((IRQ_CLIENTS, "sleep_clients_irq"),
                           (IRQ_SYSTEM, "sleep_system_irq")):
            require(self.read(VECTORS + 4 * line, "I") == (self.symbols[name],),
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
