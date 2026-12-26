"""Full sleep cycle from a scheduler vote to the restored tick timer."""

from board import CONTROLLER
from machine import RETURN, require
from records import Records
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from sleep import POWER, USB_IDLE
from usb import DEVICE, Usb


class PowerCycle(Usb, Records):
    def board_setup(self, settings=bytes(24)):
        self.records[123] = settings
        if self.tracing:
            self.cpu.set_reg(5, 0)
            self.cpu.set_reg(7, CONTROLLER)
            self.cpu.set_reg(8, POWER)
            self.hook(0x1E2C316, lambda *_: self.cpu.set_reg("rets", RETURN))
            self.call(0x1E2C2B8)
            self.cpu.del_breakpoint(0x1E2C316)
            del self.hooks[0x1E2C316]
        else:
            self.call("board_power_setup")
        for offset, name, pc in ((352, "board_sleep_enter", 0x1E03C14),
                                 (356, "board_sleep_exit", 0x1E03C90),
                                 (368, "board_power_off", 0x1E03CFE)):
            require(self.read(POWER + offset, "I") == (self.symbols.get(name, pc),), name)


    def prepare_sleep(self):
        self.start_timers()
        self.board_setup()
        seed_scheduler(self, (0,))
        self.write(CONTROLLER + 404, "2I", self.symbols.get("charger_input_wake", 0x1E0B24C),
                   self.symbols.get("charger_full_wake", 0x1E0B26A))
        self.write(DEVICE, "B", 41)
        self.write(SCHEDULER, "I", 2)
        self.write(DEADLINE, "I", 30)
        self.write(USB_IDLE, "I", 1)
        self.write(POWER + 28, "4I", 20, 1, 129, 610)
        self.write(POWER + 348, "3B", 2, 3, 5)
        self.p33.counters.update({2: 1024, 4: 3277})
        self.p33.regs.update({9: 0xA5, 0x46: 32, 0x58: 128})
