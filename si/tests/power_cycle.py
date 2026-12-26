"""Full sleep cycle from a scheduler vote to the restored tick timer."""

from kernel import DEADLINE, SCHEDULER, seed_scheduler
from sleep import POWER, USB_IDLE
from usb import DEVICE, Usb


class PowerCycle(Usb):
    def prepare_sleep(self):
        self.start_timers()
        self.configure()
        seed_scheduler(self, (0,))
        self.write(POWER + 352, "2I", self.symbols.get("board_sleep_enter", 0x1E03C14),
                   self.symbols.get("board_sleep_exit", 0x1E03C90))
        self.write(DEVICE, "B", 41)
        self.write(SCHEDULER, "I", 2)
        self.write(DEADLINE, "I", 30)
        self.write(USB_IDLE, "I", 1)
        self.write(POWER + 28, "4I", 20, 1, 129, 610)
        self.write(POWER + 348, "3B", 2, 3, 5)
        self.p33.counters.update({2: 1024, 4: 3277})
        self.p33.regs.update({9: 0xA5, 0x46: 32, 0x58: 128})
