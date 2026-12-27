"""Full sleep cycle from a scheduler vote to the restored tick timer."""

from app_stages import ADC_SETUP, BOARD_POWER, call_stage
from board import CONTROLLER
from machine import require
from records import Records
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from sleep import POWER, USB_IDLE
from usb import DEVICE, Usb

BOARD_CALLBACKS = ((352, "board_sleep_enter", 0x1E03C14),
                   (356, "board_sleep_exit", 0x1E03C90),
                   (368, "board_power_off", 0x1E03CFE))


class PowerCycle(Usb, Records):
    def board_setup(self, settings=bytes(24)):
        self.records[123] = settings
        # The board installs callbacks with the power handle, controller
        # and cleared off-mode byte live across the preceding timer setup.
        self.cpu.set_reg(5, 0)
        self.cpu.set_reg(7, CONTROLLER)
        self.cpu.set_reg(8, POWER)
        call_stage(self, BOARD_POWER, ADC_SETUP)
        for offset, name, pc in BOARD_CALLBACKS:
            require(self.read(POWER + offset, "I") == (self.symbols.get(name, pc),), name)

    def enable_sleep(self):
        self.call(self.symbols.get("devices_start", 0x1E29934), budget=30000)
        self.write(DEVICE, "B", 41)
        self.write(USB_IDLE, "I", 1)
        self.write(POWER + 28, "4I", 20, 1, 129, 610)
        self.write(POWER + 348, "3B", 2, 3, 5)
        self.p33.counters.update({2: 1024, 4: 3277})
        self.p33.regs.update({9: 0xA5, 0x46: 32, 0x58: 128})

    def prepare_sleep(self):
        self.start_timers()
        self.board_setup()
        seed_scheduler(self, (0,))
        self.enable_sleep()
        self.write(SCHEDULER, "I", 2)
        self.write(DEADLINE, "I", 30)
