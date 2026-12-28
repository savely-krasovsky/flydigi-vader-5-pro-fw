"""Full sleep cycle from a scheduler vote to the restored tick timer."""

from addresses import at, field
from app_stages import ADC_SETUP, BOARD_POWER, call_stage
from board import CONTROLLER, POWER_CONTROL
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from machine import require
from records import Records
from sleep import POWER, USB_IDLE
from usb import DEVICE, Usb

BOARD_CALLBACKS = ((field("PowerState.enter"), "board_sleep_enter"),
                   (field("PowerState.exit"), "board_sleep_exit"),
                   (field("PowerState.power_off"), "board_power_off"))


class PowerCycle(Usb, Records):
    def board_setup(self, settings=bytes(24)):
        self.records[123] = settings
        # The board installs callbacks with the power handle, controller
        # and cleared off-mode byte live across the preceding timer setup.
        self.cpu.set_reg(5, 0)
        self.cpu.set_reg(7, self.at(CONTROLLER))
        self.cpu.set_reg(8, self.at(POWER))
        call_stage(self, BOARD_POWER, ADC_SETUP)
        for offset, name in BOARD_CALLBACKS:
            require(self.read(POWER + offset, "I") == (self.symbols[name],), name)

    def enable_sleep(self):
        self.call("devices_start", budget=30000)
        self.write(DEVICE, "B", 41)
        self.write(USB_IDLE, "I", 1)
        self.write(at("power", "overhead"), "4I", 20, 1, 129, 610)
        self.write(at("power", "stabilization[4]"), "3B", 2, 3, 5)
        self.p33.counters.update({2: 1024, 4: 3277})
        self.p33.regs.update({9: 0xA5, 0x46: 32, 0x58: 128})

    def prepare_sleep(self):
        self.start_timers()
        self.board_setup()
        seed_scheduler(self, (0,))
        self.enable_sleep()
        self.write(SCHEDULER, "I", 2)
        self.write(DEADLINE, "I", 30)


class SupplyOff(Exception):
    pass


class ShutdownHardware:
    """Simulate PMU supply loss and the last peripheral writes before it."""

    requests = 0
    delayed = False

    def shutdown_ports(self):
        # A running application may already have programmed some of these ports.
        for reg in (POWER_CONTROL, POWER_CONTROL+64, POWER_CONTROL+68, 0x1E2400, 0x1E240C,
                    0x1E1C00, 0x1E1D00, 0x1E1E00):
            self.regs.setdefault(reg, 0)
        for base in (0x1E1400, 0x1E1500):
            for reg in range(base, base+12, 4):
                self.regs.setdefault(reg, 0)

    def fill(self, dst, value, size, unused):
        if dst != 0x1E1900:
            return super().fill(dst, value, size, unused)
        require(value == 0 and size == 244, "Clear wireless analog registers")
        self.events.append(("clear", dst, size))
        self.regs.update(dict.fromkeys(range(dst, dst+size, 4), 0))
        return dst

    def mmio(self, address, width, write, value):
        result = super().mmio(address, width, write, value)
        if write and address == POWER_CONTROL and value & 4:
            self.requests += 1
            if not self.delayed:
                raise SupplyOff
        return result
