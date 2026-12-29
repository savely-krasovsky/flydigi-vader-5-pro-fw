# Coverage of the factory code

[SI 3.6.0.5](../README.md)

`make diff TARGET=si` writes `out/si/execution.json` with the instruction bytes
of the factory image that the comparisons of functions and the scenarios
reach. The factory map counts 188,452 bytes of code. They reach 184,760 of
them (98.04%).
This page explains the other 3,692.

| Not reached | Bytes |
| --- | ---: |
| Paths that this board cannot take | 1,822 |
| Code that this image leaves out, or takes from the mask ROM | 1,636 |
| Open | 234 |

The report lists the first group in `execution_limits.reasons`, and the others
in `other_ranges`. [execution_limits.py](../tests/execution_limits.py) has the
address of each range and checks its surroundings in the factory image. A range
that a test does reach counts as executed and appears under `observed`.

The image leaves out what nothing calls: `printf` and its number parser, the
return to the mask ROM loader, the cache setup of the flash driver and an SDFILE
reader. The factory image also has flash copies of string functions, whose
callers use the mask ROM. These functions were compared before they went, and
the tag `si-reconstruction-v1` has them. Most of the open bytes are in the
libraries, such as the branch for short keys in `function_E3`.

Reaching an instruction in a conditional block does not prove that it had an
effect: the trace comes before the condition.

## Paths that this board cannot take

This assumes ordinary entry points, valid returns and task frames, and the
configuration of this board.

| Group | Bytes |
| --- | ---: |
| [Clock names](#clock-names) | 1,022 |
| [Queue sends](#queues-and-empty-tables) | 170 |
| [Empty tables](#queues-and-empty-tables) | 92 |
| [Heap](#memory) | 120 |
| [Wake pads](#wake-pads-home-and-shutdown) | 12 |
| [Home and shutdown](#wake-pads-home-and-shutdown) | 28 |
| [Calls that do not return, reset](#calls-that-do-not-return) | 260 |
| [Selectors](#selectors) | 20 |
| [USB sector transfers](#memory) | 12 |
| [MMU page base](#memory) | 2 |
| [Pools and allocators](#memory) | 48 |
| [Names, USB mode and rumble](#selectors) | 10 |
| [Packets](#packets) | 18 |

### Clock names

A clock query compares a name with the rows of a table until the first match.
Each caller asks for a fixed name, so the later comparisons and the other rates
never run. The factory repeats the query in every caller. Here it is one
[function](../cpu/br23/clock_lookup.c).

| Caller | Name | Bytes |
| --- | --- | ---: |
| [`dongle_transition`](../apps/gamepad/dongle.c) | sys | 112 |
| [`app_core`](../system/init.c), [ADC startup](../cpu/br23/adc.c) | lsb | 102 |
| [`tick_start`](../kernel/tick.c) | sys | 110 |
| `tick_restart` | sys | 110 |
| `tick_resume`, two queries | sys | 220 |
| [`nor_enter`](../cpu/br23/nor_bus.c) | sys | 110 |
| [`charger_start`](../cpu/br23/charger_start.c) | timer | 72 |
| [`timer_clock_start`](../kernel/timer_list.c) | timer | 68 |
| [`timer_clock_restart`](../cpu/br23/clock.c) | timer | 68 |
| [`spi_set_rate`](../cpu/br23/spi.c) | spi | 50 |

### Queues and empty tables

* Every caller of the [queue sender](../kernel/queue.c) passes zero ticks, so
  the factory's code to wait for space never runs. This image has none.
* The three [initializer tables](../linker/init.ld) that `app_core` walks
  after `board_init` are empty. So are the tables of
  [static timers](../kernel/timer_list.c) and
  [synchronous TWS calls](../sdk/btctrler/tws_call.c). These loops account for
  12, 28 and 52 bytes.

### Memory

* The [page helper](../kernel/heap_internal.h) treats zero and `UINTPTR_MAX` as
  requests for the first and the last page. Only [heap
  initialization](../kernel/heap.c) passes them. `take_block` passes addresses
  inside the heap, and the release always a negative size.
* The [mass storage worker](../usb/mass.c) sets `MASS_READY` before each
  [batch](../usb/transfer.c) and holds the mutex, so the fallbacks for a missing
  flag never run.
* `mmu_map` would use a physical base before the
  [MMU](../kernel/mmu.c) starts, but there are no free pages at that time.
* [Packet pools](../sdk/btctrler/packet_pool.c) are always aligned and present.
  Four assertions check the opposite.
* [LE allocation](../sdk/btctrler/le_service.c) halts on failure and
  [transmit allocation](../sdk/btctrler/bulk.c) waits. Six LE callers and two
  transmit callers still check for a null result.

### Wake pads, Home and shutdown

* The [board](../apps/gamepad/board/power.c) wakes from PA15, D+ and the
  [charger](../cpu/br23/charger_start.c). Two returns in the factory's
  `wake_pin_configure` need a pin outside every group that the function itself
  selects from.
* Home comes from Main over SPI. The [local key](../apps/gamepad/board/buttons.c) always
  reads as released, so the branches for a held key in
  [gamepad.c](../apps/gamepad/input/gamepad.c) and [Bluetooth task](../apps/gamepad/bt/task.c)
  never run.
* [`shutdown_power_off`](../cpu/br23/shutdown.c) repeats its request until the
  power is gone, so the loop after the call never runs.

### Calls that do not return

| Range | Bytes |
| --- | ---: |
| After the 109 calls of `cpu_assert_debug`, which locks interrupts and loops | 218 |
| After `context_start` | 2 |
| After the RTI that starts the first task. [Tested alone](../tests/test_context.py) | 26 |
| Between functions in RAM | 8 |
| Loops of the [reset routine](../kernel/reset.S) over empty regions | 6 |

### Selectors

* A peer's [channel configuration request](../sdk/btstack/signaling.c) selects
  HID control, HID interrupt or nothing. The factory also has a case for
  RFCOMM, which only the outgoing path uses.
* The [inquiry receiver](../sdk/btctrler/inquiry_rx.c) checks for an action that no
  path to that check can carry.
* The [current task](../kernel/task_config.c) always has a name, and no
  [device name](../driver/device.c) has `UINT32_MAX` characters.
* [USB mode](../usb/mode.c) tests a register for zero twice.
* [USB rumble](../apps/gamepad/switch/rumble_usb.c) checks a bit mask that covers every
  frequency which gets there.

### Packets

* A command that fits the buffer of the [HCI encoder](../sdk/btstack/hci.c) cannot
  fail the check of its length.
* The only caller of [`send_response`](../sdk/btctrler/le_receive.c) sends 12
  bytes, and the packet holds 48.
* [AFH](../sdk/btctrler/afh.c) has three banks for three frames, so a frame always
  finds one.
* The [packet builder](../sdk/btctrler/tws_transfer.h) always sets `SYNC_DATA`,
  which [`tws_send_pending`](../sdk/btctrler/tws_transmit.c) checks.
* The `audio` field of a packet is 0 or 1. A jump in
  [disconnect](../sdk/btctrler/lmp_release.c) needs a third value.

## States that the tests inject

Some comparisons supply states that this board does not create by itself. They
show that both images do the same, not that the state occurs.

| Test | State |
| --- | --- |
| [TWS data](../tests/diff/test_diff_tws_data.py) | A transfer queue in RAM code. It adds 4 bytes, which the report counts apart in `isolated_tws_queue`. Without it the comparisons reach 184,756 bytes |
| [TWS clock](../tests/diff/test_diff_tws.py) | A clock offset from a second device |
| [Discovery](../tests/diff/test_diff_discovery.py) | A full transmit pool, an exchange base that is too high |
| [Role change](../tests/diff/test_diff_radio_switch.py) | A scan window that another writer changes |
| [Classic transmit](../tests/diff/test_diff_radio_tx.py) | A bank that switches between two reads, invalid packets |
| [Memory](../tests/diff/test_diff_memory.py), [pools](../tests/diff/test_diff_buffer.py) | Damaged headers and a delayed reset. The emulator goes on after `trigger`, where a debugger may stop |
| [Wake pads](../tests/diff/test_diff_wakeup.py) | An unsupported pad and a delayed reset |
| [Power off](../tests/diff/test_diff_power_cycle.py) | A supply that stays on |
| [SPI](../tests/diff/test_diff_bus.py) | A pin group for SPI0, which the board does not have |
| [Sleep clock](../tests/diff/test_diff_sleep_clock.py) | The low-speed crystal and the RC oscillator as the source |
