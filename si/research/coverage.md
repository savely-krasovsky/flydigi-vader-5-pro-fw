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
