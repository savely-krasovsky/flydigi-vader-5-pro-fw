"""Invoke the scheduler's low-power callbacks through its registered client."""

from context import Contexts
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
