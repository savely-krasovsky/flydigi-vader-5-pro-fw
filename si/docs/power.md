# Clock, power and wakeup

[SI 3.6.0.5](../README.md)

## Clocks

[Clock startup](../driver/clock_boot.c) reads the eFuse trim and configures
the PLL for 192 MHz. Once scaling is enabled, the [PLL driver](../driver/pll.c)
selects the first profile whose system limit covers the request. It uses
the last profile if no row qualifies or scaling is disabled.
Flash modes 3, 5, 7 and 9 lower the serial clock
limit to 50 MHz in all four voltage profiles. The [runtime switch](../driver/clock_switch.c)
walks the clock clients before and after changing the dividers.
The board, I/O, timer and tick clients register their stop and restart
callbacks with `CLOCK_CRITICAL_HANDLE_REG`. As in the [BR23 driver
script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/driver/cpu/br23/driver_lib.ld),
the [linker](../reconstruction/spi.ld) collects `.clock_critical_txt`
immediately after the SPI overlay. The [link tests](../tests/test_layout.py)
check both pointers in each entry in traversal order.

[Clock tests](../tests/diff/test_diff_clock.py) compare voltage and PLL selection, all
16 flash modes, the bus divider boundaries and both timer clients during
system clock changes. [Flash tests](../tests/diff/test_diff_flash.py) check all 256
serial flash divider values and the order of the cache and bus polls.
The divider routine must stay in RAM across the clock write. Inlining
it into the PLL code would fetch instructions from the disabled flash.
The emulator checks every fetch while SFC is off. Its timer supplies the
completion flag for the three eFuse reads. There is no analog PLL or
crystal model.

## P33 and interrupt locks

Both builds use the toolchain's LTO wrapper for the [P33 bus](../driver/p33.c),
[interrupt masks](../system/interrupt.c), fault handlers, SPI routing and
[SPI transfers](../driver/spi_dma.c). The SDK's interprocedural register
allocation option (`-enable-ipra`) lets callers preserve operands across
these short calls without saving extra registers. The `.ram_code.p33`
section keeps the P33 bus in internal RAM when the compiler merges objects.
The interrupt gates use their own RAM entries. Their compiler fences keep
ordinary memory accesses in the masked interval and emit no instructions.
The lock count is an unsigned word. An unmatched unlock wraps it to
`UINT32_MAX` and skips STI. [Kernel tests](../tests/diff/test_diff_kernel.py)
check the enable bit and active priority bits across both wrap boundaries.
A pending timer IRQ during a page transfer under two locks waits until
the outer unlock has published a zero count.
PMU timer reads and writes use the same [bus protocol](../driver/p33_bus.h).
The [sleep timer](../driver/sleep_timer.c) notifies clients of the planned
duration before the board saves its peripherals. After the regulators
and [peripherals](../driver/power_restore.c) are back, the [wake timer](../driver/wake_timer.c)
reads the elapsed cycles on early wake. Both paths share the conversion
to microseconds. The scheduler advances by the elapsed time in that case.

## Sleep at startup

On [cold boot and restart](../tests/nor_boot.py), the idle task calls
`power_sleep` twice before the first input service. Both times the next
deadline is two ticks away. [Power setup](../driver/power_setup.c)
clears `power.flags`, so [timer setup](../driver/wake_timer.c) leaves the
system client list empty. Neither image enters PMU standby in these boots.

The [scheduled sleep test](../tests/diff/test_diff_power_cycle.py) separately
exercises entry and wake. Its [timer fixture](../tests/sleep.py) sets
the system sleep flag (`0x04`) before registering the scheduler client.
This tests the callbacks under that condition. It does not establish
that the board enables standby during normal operation.

## Sleep clock

The [sleep source](../driver/sleep_source.h) programs the oscillator both at
power-on and on a [client sleep request](../driver/client_sleep.c). The
BR23 helper `__tcnt_us` in `cpu.a(power_hw.c.o)` rounds a 64-bit product
up to whole cycles and returns a 32-bit interval. The PI32v2 addition
also leaves the high word in the second register. The
[tests](../tests/diff/test_diff_sleep_timer.py) check both the return value used by
the caller and that extra word at the overflow boundary.

The [sleep clock](../driver/sleep_clock.c) can receive a zero rate while
changing sources. PI32v2 integer division returns zero on a zero divisor.
Both `div.u.rrr` and `div.s.rrr` have this behavior in the
[PI32v2 hardware measurements](https://github.com/jvitkauskas/pi32v2-isa/blob/252f224d3f35598d65120ec32558a6cc2166785e/isa/pi32v2.toml#L4497-L4541).
The [divider wrappers](../system/arithmetic.h) use those operations because C
leaves division by zero undefined. The [contact tests](../tests/diff/test_diff_track.py)
also check that zero-duration drag steps produce no motion on either axis.
The [clock tests](../tests/diff/test_diff_sleep_clock.py)
check all seven stabilization delays and the RC measurement window.
When averaging is disabled after a valid sample, the interrupt writes the
preceding word. The TWS transmit queue pointer occupies that same word.

## Wake sources and fault reports

The [BR23 diagnostics](../system/trace.h) read the PI32v2 return register
even with the log sink disabled. The memory and timer objects in
`system.a` still contain these volatile reads in their LLVM IR. They
also appear on the packet release paths and after a failed event enqueue.
With bit 7 of the wake source set, [the driver](../driver/wake_source.c)
samples the interrupt return address and stack pointers before halting.
[The wake tests](../tests/diff/test_diff_wakeup.py) check the last sampled pointer and
the terminal loop in addition to the returning paths. On the pad event
the interrupt reads the first byte of internal RAM. Address zero is RAM
on this target. A volatile byte access with the pinned freestanding
compiler preserves this load. Changing the selector during the P33 read
confirms the handler uses the earlier sample for acknowledgement. The
source of this selector on a physical board remains unknown.

## Charge comparators and USB power

Swapping the two charger callback addresses confirms that the wake logic tests them for
presence and calls the fixed handler for each event. An input wake starts
the input timer even if the stored pointer names the full-charge handler.

[Charger startup](../driver/charger_start.c) applies the eFuse trim and
checks the supply over 20 nominal 1 ms intervals. Six positive samples are
enough. Timer 0 reads its clock for every interval. The
[startup tests](../tests/diff/test_diff_charge.py) change that clock halfway through
the sample window and check the ROM lookup order.

[The timer callbacks](../driver/charger_detect.c) distinguish a stable
supply, no input and an input below the battery threshold. The latter
keeps the online flag set but reports no input power to Main. The
wake handlers see the full timer handle during cancellation. The timer
service receives the low 16 bits and the callback clears the handle
only when the service returns.

The [running board test](../tests/charge_cycle.py) follows a restart and a
Main identification request. Four P33 wakes drive 275 Timer 1 interrupts
between 55 SPI and LED frames. With the board's off filter of 100, the
charger reports input on sample 51, full on 26, low supply on 51 and loss
of supply on 111 of the respective stages. The low supply event initiates
USB disconnect while the charger still reports online. The test compares
the order of events reaching `app_core`, the USB transactions and Main's
input power bit. Comparator levels and interrupt timing are simulated.

## Shutdown

The [shutdown path](../driver/shutdown.c) stops the user task, signals the
RTC pin and enters [soft off](../driver/soft_off.c). The preparation step
selects the LDO, invokes the board power-off callback and samples the
remaining wake sources with interrupts masked.
The final loop runs in RAM. Tests check the 5 V input condition and trace
the shutdown of USB, flash, SPI, SD and I²C to the first PMU power-down
write. With a delayed supply cut, SI increments its retry counter, clears
the analog registers again and calls `board_disconnect_usb` in flash.
The flash controller is still disabled. The ordinary model stops before
that fetch. A separate test assumes that the previously executed
instructions in `board_disconnect_usb` and `usb_disable` remain cached.
It checks every retry against the first pass and observes the P33 reset
request after 101 power-down writes. Delaying the effect of that reset
allows a 102nd write and a second reset request, with the flash controller
still off. Actual cache retention and supply timing remain unverified.
