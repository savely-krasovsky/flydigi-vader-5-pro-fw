# Clock, power and wakeup

[SI 3.6.0.5](../README.md)

## Clocks

The [board](../apps/gamepad/board/power.c) supplies a 24 MHz crystal and
requests 192 MHz at startup. The standby delay uses that same initial rate
in cycles per microsecond. The [BR23 driver](../cpu/br23/clock_boot.c) sets
the PLL to 480 MHz. The dongle lowers the system clock to 96 MHz, and USB
needs 192 MHz. The [clock plan](../cpu/br23/clock_plan.c) selects the first
profile that is fast enough.

| System, MHz | Peripherals, MHz | Core voltage |
| ---: | ---: | ---: |
| 96 | 32 | 1.05 V |
| 120 | 40 | 1.08 V |
| 160 | 53 | 1.14 V |
| 192 | 64 | 1.20 V |

The flash runs at up to 100 MHz, or 50 MHz in the modes with four data lines (3,
5, 7 and 9). A driver that depends on the clock registers two functions with
[CLOCK_CRITICAL_HANDLE_REG](../include_lib/driver/cpu/br23/asm/clock.h).
They stop it before a change and restart it after. The [SDK check](sdk.md#checking-board-settings-against-an-sdk)
compares the callback table entry with the one the selected SDK generates.

The clock change must not fetch code from flash, see
[Flash and records](storage.md#spi0-and-instruction-fetch). There is no model of
the PLL or the crystal, so the tests only check the registers.

## Sleep

The PMU has its registers behind the [P33 bus](../cpu/br23/p33.c). Each transfer
holds the interrupt lock and runs from RAM.

[power_sleep](../cpu/br23/power.c) takes the deadlines of the scheduler and the
other clients and sets the [wake timer](../cpu/br23/wake_timer.c). Then it tells
the clients, saves the [peripherals](../cpu/br23/power_io.c) and lowers the
regulators. The flash controller is off in standby. After an early wake the
scheduler advances by the time that has really passed.

The [board configuration](../apps/gamepad/board/power.c) uses the 24 MHz
system crystal divided by 64 for the wake timers. It selects 3.4 V on VDDIOM
and 2.8 V on VDDIOW. The [BR23 driver](../cpu/br23/power.c) programs those
two fields separately, preserving the other bits of `P3_ANA_CON5`.

[The kernel](../kernel/sleep.c) asks [USB](../usb/mode.c), OTG and the
high-resolution timer whether they are idle, in that order. It calls each
handler twice and uses the second answer. The [sleep test](../tests/diff/test_diff_sleep.py)
checks the names, callbacks and order against the factory image.

The board starts with the system sleep flag (`0x04`) clear. No client
registers and the emulated boots never enter standby. The
[tests](../tests/diff/test_diff_power_cycle.py) set the flag themselves. Whether
the controller ever sets it in use is not known.

The [RC clock](../cpu/br23/sleep_clock.c) is calibrated against the main clock.
While its source changes, its rate can be zero. A division by it then gives
zero, as the divide instruction of the factory code does.

## Wake sources

[wake_source.c](../cpu/br23/wake_source.c) handles the wake pins, the charger
comparators and the RTC pads. Bit 7 of the source reports a fault: the handler
reads the registers and stops. For an RTC pad the factory takes the pad number
from the byte at address 0. What writes that byte is not known.

## Charger

The [board settings](../apps/gamepad/board/charge.c) select 4.2 V and an end
current of 15 mA. At startup the [driver](../cpu/br23/charger_start.c) takes
20 samples 1 ms apart. Six with a supply are enough.

Later the comparators wake it, and a [2 ms timer](../cpu/br23/charger_detect.c)
waits for a stable state:

| State | Samples | Effect |
| --- | ---: | --- |
| Supply present | 51 | Main sees input power, USB connects |
| Battery full | 26 | `app_core` gets the event |
| Supply present but below the battery | 51 | Main sees no input power, USB disconnects. The charger stays online |
| Supply gone | 111 | The charger goes offline |

The [dongle](../apps/gamepad/dongle.c) forwards charger events to the
[gamepad charge handler](../apps/gamepad/app_charge.c). It posts the USB
connect event before updating the charge status. On disconnect it updates
the status first. The idle application ignores charger events.

The [charge test](../tests/charge_cycle.py) goes through all four with simulated
comparators.

## Shutdown

The [shutdown](../cpu/br23/shutdown.c) stops the user task, selects the LDO, arms
the wake sources and cuts the power from a loop in RAM with interrupts masked.
If the 5 V input has already changed, it asks for a reset first. It also asks
for one on each pass after 100 attempts.

A repeated pass calls `board_disconnect_usb`, which is in flash, while the flash
controller is off. This works only if the code is still in the cache. The
factory does the same, and it has not been checked on hardware.
