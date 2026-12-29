# Reset and application startup

[SI 3.6.0.5](../README.md)

## Boot order

1. [reset.S](../kernel/reset.S) takes the parameters of the loader, clears BSS
   and copies the RAM image. The loader itself is not part of this repository.
2. [kernel.c](../kernel/kernel.c) prepares the MMU and stack arena.
   [setup_arch](../cpu/br23/setup.c) sets up the four-second watchdog,
   clocks, debug unit, timers and CRC. The kernel creates `app_core` and
   starts the scheduler.
3. [The application task](../system/init.c) checks library versions and runs
   the early and platform initcalls. The radio sets both crystal capacitors
   to 4, the event service starts, then the file system and record stores.
4. [The gamepad board](../apps/gamepad/board/board.c) starts GPIO and power.
   It installs the [sleep callbacks](../apps/gamepad/board/power.c) before
   reading [record 123](../apps/gamepad/settings/settings.c) to choose the
   wake pins. It then starts the ADC, reads the
   [radio settings](../apps/gamepad/user_cfg.c) and starts the
   [charger](../apps/gamepad/board/devices.c) with the
   [board settings](../apps/gamepad/board/charge.c). It selects LDO15 on
   both battery and external power.
5. After the remaining initcalls the [application registry](../system/application.c)
   calls [app_main](../apps/gamepad/app_main.c) to start `dongle`. The other
   application, [idle](../apps/gamepad/idle.c), flushes the task queue on `ACTION_IDLE`.
6. The [dongle](../apps/gamepad/dongle.c) lowers the clock from 192 to 96 MHz, loads
   the peers and the mode, and starts the Bluetooth controller, the
   [link to Main](main-link.md), the mapping, `user_main`, `btstack` and
   `btmainstack`. A USB connection raises the clock to 192 MHz again.

The initcall, module and late tables are empty on this board but still run. The
[development image](building.md#room-for-new-code) shows how to add an entry.

## User task

[user_main](../apps/gamepad/user.c) does the regular work. One pass takes one 10 ms
tick: battery, motion history, player indicator, Switch reconnection, charge
state, [gamepad](gamepad.md) and lights.

* While the charger is active, PA8 high for ten passes means a full battery.
* PA15 low for 18 passes in a row turns the controller off.
* Every ten passes the task checks the
  [reconnection timer](../apps/gamepad/reconnect.c). It tries again about every 10
  seconds, for about a minute.

A firmware update over the [serial profile](../apps/gamepad/bt/serial.c) pauses the
task. The pause ends 101 iterations of three ticks after the last packet, about
3 seconds. Main still gets its SPI replies meanwhile. The task stops for any
nonzero pause value, but [USB reports](../apps/gamepad/usb/hid.c) only for 1.

## Battery

[Timer 3](../cpu/br23/adc.c) scans the ADC at 10 kHz. After the first battery
sample it takes a reference sample, then repeats 20 battery samples and one
reference. The voltage uses the mean of eight samples of each. The reference
is 1168 mV, corrected in steps of 3.2 mV from the eFuse. The battery is behind
a divider by four. Without a reference the result is zero. The accuracy on
hardware is not measured.

[battery.c](../apps/gamepad/power/battery.c) averages 64 readings and moves the level from 0
to 4 one step at a time, with separate thresholds for up and down.

## Saved state

| Record | Contents |
| ---: | --- |
| 116 | Last Classic peer |
| 119 | Four Classic peers: primary, alternate, Switch and Bluetooth |
| 104 | LE peers |
| 120 | Mode and choice of host |
| 121 | One request to pair or connect after a reset, then cleared |

The dongle accepts modes 15, 18 (Switch), 19 (Bluetooth) and 20 (Flashplay) from
record 120, and takes Switch for anything else. Record 121 accepts any mode.

A read of a missing record leaves its buffer alone. The factory uses one stack
buffer for several records and does not check the result, so on an empty store
it takes leftovers of the stack for peers. This image
[does the same](verification.md#known-differences).

With an empty store the radio measures its trim and saves it in record 93. A
second start then writes nothing. The [boot tests](../tests/first_boot.py) also
cut the power between flash operations: the next start repairs the store. They
do not cover a cut inside an operation.
