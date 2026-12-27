# SI execution gaps in 3.6.0.5

After [setup](../README.md#tools-and-reference), run
`make -C si SDK=1 regions` from the repository root. In
`si/out/sdk/regions.json`, each entry in `gaps` lists half-open **file
offsets** under `ranges`. The PCs below are **execution addresses** in
the [factory map](../reconstruction/layout.map). These observations apply
to the paths described here. They add no bytes to measured coverage.

## Fixed clock names

Each inlined [clock query](../driver/clock_lookup.h) compares names until
the first match. To check a row in [Ghidra](ghidra/), follow the return
from ROM `strcmp` at `0x1127b8` to the listed PC. At that call both
arguments point to the same string in the [literal pool](../reconstruction/literals.h)
at `0x1e14578`. The offsets in the second column are decimal.

| Caller | Name and offset | PC after matching call | Unvisited bytes |
| --- | --- | --- | ---: |
| `tick_start` | sys +80 | `0x1e2ebf4` | 110 |
| `tick_restart` | sys +80 | `0x1e2e8a2` | 110 |
| `tick_resume` | sys +80 | `0x1e2ea92`, `0x1e2eb24` | 220 |
| `nor_enter` | sys +80 | `0x73a` in RAM | 110 |
| `charger_start` | timer +240 | `0x1e0c7e0` | 72 |
| `timer_clock_start` | timer +240 | `0x1e2a8dc` | 68 |
| `timer_clock_restart` | timer +240 | `0x1e0ca26` | 68 |
| `spi_set_rate` | spi +72 | `0x1e02880` | 50 |

Sum the lengths of the eight `.text.*` entries, excluding the six-byte
null-configuration assertion at file offset `0xc808` in `charger_start`.
The **808 bytes** cover later comparisons and alternate rate selections.
Changing a clock rate leaves the name and the matching branch unchanged.

## VM bank limits

The [write tests](../tests/diff_vm.py) leave one byte or zero bytes free
in a 4 KiB bank. A second write requests a P33 reset only in the latter
case. The model retains power to observe the return from the reset call
at `0x1e0d7f0`. On restart from NOR, the original record survives and the
second record remains absent.

Two other checks in [vm_append](../storage/vm_write.c) remain unvisited.

* At `0x1e0d6f6` (8 bytes), the spare bank needs a pending erase. Both
  pending fields start at zero. The only assignment in the VM driver clears
  the field after [erasure](../storage/vm_flash.c).
* At `0x1e0d7c4` (16 bytes), the write cursor is at or below the bank
  start. [Formatting](../storage/vm_flash.c), [index recovery](../storage/vm.c)
  and [collection](../storage/vm_collect.c) all reserve a four-byte marker
  before the first record.

## Wake pin selection

The two [board profiles](../driver/wakeup.c) select PA15 and D+.
[Charger setup](../driver/charger_start.c) adds input 63. For a wider
check, pass each byte value as the pin in a `WakePin` with pull and falling
edge enabled, attributes 2 and channel 2. Use the [wake model](../tests/wakeup.py)
and stop at the first P33 reset write (bit 4 at `0xa0`) as in the
[fault tests](../tests/diff_memory.py). Of the 256 values, 45 configure a
pad, 15 request reset from the GPIO lookup at `0x1e0b068` and 196 from
the USB fallback at `0x1e0b102`.

Three ranges in `wake_pin_configure` remain unvisited in this sweep.

* At `0x1e0b00c` (6 bytes), the outer selector has no matching group.
  At `0x1e0af64` pins below 56 select groups 0, 16, 32 or 48. All other
  inputs select group 61 or 63. The GPIO bounds check at `0x1e0af94`
  also cannot reach the return at `0x1e0b010` with a bank above 3.
* At `0x1e0b0de` (6 bytes), an auxiliary pin differs from both 63 and 64.
  Only those two pins select this group at `0x1e0af6e`.
* At `0x1e0b106` (2 bytes), routing resumes after an unsupported USB pad
  requests reset. A reset that returned would leave the original line
  number unspecified. The C driver returns without routing in that case.

## Home and the shutdown exit

The [power button test](../tests/power_button.py) reaches the live
shutdown path. The following bytes still have no observed execution.

* At `0x1e0c15e`, `bluetooth_task` calls
  [board_home_released](../driver/buttons.c) at `0x1e03db8`. That routine
  always returns 1. The 14 bytes at `0x1e0b646` implementing the alternate
  1,000-tick wait require a zero result. Home arrives in Main's SPI
  payload. The active-low input on PA15 is sampled separately.
* At `0x1e0c198`, the task calls [shutdown_power_off](../driver/shutdown.c)
  in RAM. The two-byte loop at `0x1e0c19c` would require that call to
  return. The callee repeats its power-down request until the supply is
  lost or the chip resets.
* At RAM PC `0x396`, the two-byte branch would begin another retry after
  the P33 reset request on attempt 101. The delayed-supply model in
  [the power tests](../tests/diff_power_cycle.py) stops when that request
  completes. The initial supply cut model stops at the first power-down
  write at `0x37a`.
