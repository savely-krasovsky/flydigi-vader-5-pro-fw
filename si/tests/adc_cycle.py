"""Battery conversions in the input task on either side of USB attachment."""

from addresses import at
from board import controller
from boot_contract import interrupt
from machine import require
from test_diff_adc import ADC, HISTORY, LAST, LEVEL, READY, RESULT, SLOT, TICK, TIMER3

ANA_CON4 = 4
TOTAL = controller("battery_sum")


class BatteryScan:
    def __init__(self):
        self.count = 0
        self.rows = [[0]*8, [0]*8]

    def interval(self, pair):
        # Timer 3 runs at LSB / 4. Complete each conversion before the next
        # scan interrupt for the 2 ms between Timer 1 interrupts.
        lsb = 32000000 if self.count < 50 else 64000000
        for cpu in pair:
            require(cpu.read(at("peripheral_rate"), "I") == (lsb,) and
                    cpu.regs[TIMER3+8] == 1600 and cpu.regs[TIMER3] & 0x3fff == 0x11,
                    "ADC interval")
            if not self.count:
                require(next(cpu.samples, None) is None and
                        cpu.read(at("boot_info", "trim"), "H") == (0x3210,), "Boot ADC trim")
                require(cpu.read(LEVEL, "B") == cpu.read(at("power", "weak_level"), "B") == (0,),
                        "Weak supply")
                cpu.samples = None  # End the polling model used by trim.

        for _ in range(lsb // (4 * 1600 * 500)):
            # The first conversion is for the battery. Follow it with
            # the reference, then one reference per 20 battery readings.
            slot = int(self.count % 21 == 1)
            sample = 584 if slot else 480 + self.count % 16
            for cpu in pair:
                mux = cpu.p33.regs[ANA_CON4] & 15
                require(cpu.regs[ADC] & 16 and cpu.read(SLOT, "B") == (slot,) and
                        mux == (1 if slot else 11), "Battery or reference mux")
                cpu.regs[RESULT] = sample
                cpu.regs[ADC] |= 128
                interrupt(cpu, READY)
                require(not cpu.regs[ADC] and cpu.read(LAST, "H") == (sample,), "ADC ready")
                interrupt(cpu, TICK)
            self.rows[slot] = self.rows[slot][1:] + [sample]
            self.count += 1

    def check_frame(self, pair, previous):
        battery, reference = map(sum, self.rows)
        # The loader trim word gives a bandgap of 1164 mV.
        measured = (1164 * battery // reference) * 4
        for cpu in pair:
            require(cpu.read(HISTORY, "16H") == (*self.rows[0], *self.rows[1]), "ADC history")
            for index, total in enumerate((battery, reference)):
                require(cpu.read(controller(f"adc_scan.slots[{index}].sum"), "H") == (total,),
                        "ADC rolling sums")
            require(cpu.read(TOTAL, "I") == (previous+measured,), "Task battery accumulator")
