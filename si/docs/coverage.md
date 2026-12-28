# Coverage of the factory code

[SI 3.6.0.5](../README.md)

`make diff TARGET=si` writes `out/si/execution.json` with the instruction bytes
of the factory image that the comparisons of functions reach. The factory map
counts 188,452 bytes of code. The comparisons reach 184,768 of them (98.05%).
This page explains the other 3,684. Addresses are those of the factory image,
in hexadecimal as the CPU executes them.

| Not reached | Bytes |
| --- | ---: |
| Paths that this board cannot take | 1,814 |
| Code that this image leaves out, or takes from the mask ROM | 1,636 |
| Open | 234 |

The report lists the first group in `execution_limits.reasons` with half-open
file ranges, and the others in `other_ranges`. The [annotations](../tests/execution_limits.py)
name each range and check its surroundings in the factory image. An
instruction that a test does reach appears under `observed` and counts as
executed. The denominator includes every one of these bytes.

The image leaves out what nothing calls: `printf` and its number parser, the
return to the mask ROM loader, the cache setup of the flash driver and an SDFILE
reader. The factory image also has flash copies of string functions, whose
callers use the mask ROM. These functions were compared before they went, and
the tag `si-reconstruction-v1` has them. Of the open bytes most are in the
libraries, such as the branch for short keys in `function_E3`.

| Paths that this board cannot take | Bytes |
| --- | ---: |
| [Clock names](#fixed-clock-names), [queue sends and empty tables](#nonblocking-sends-and-empty-registration-tables) | 1,284 |
| [Heap](#heap-page-adjustments), [wake pads](#wake-pin-selection), [Home and shutdown](#home-and-the-shutdown-exit) | 160 |
| Calls that do not return, the code after RTI, RAM guards, empty reset loops | 260 |
| [Selectors](#selectors-with-a-fixed-range) | 20 |
| USB sector transfers | 12 |
| MMU page base | 2 |
| Pool alignment and ownership, LE and transmit allocators | 48 |
| Task and device names, USB mode and rumble | 10 |
| [Packet sizes, ownership and header fields](#packet-sizes-and-ownership) | 18 |

This assumes ordinary entry points, valid returns and task frames, and the
configuration of this board. A trace precedes predication, so reaching an
instruction in a conditional block does not prove that it had an effect.

## States that the tests inject

The [TWS transfer tests](../tests/diff/test_diff_tws_data.py) include three groups
that install a temporary queue over eight bytes of RAM code after startup.
Without them the comparisons reach 184,764 bytes. The queue contributes only
the four-byte call to `tws_resume_rx` at `0x1e29232`. The normal completion
entry already exercises the callee. `isolated_tws_queue` in the report counts
this apart.

Some comparisons supply states that the stock board does not normally
create. For example, the [queue tests](../tests/diff/test_diff_tasks.py) transfer a
heap allocation to a queue before destroying it. The [memory tests](../tests/diff/test_diff_memory.py)
delay the P33 reset on a damaged packet or pool header. The second
reset request follows publication of the channel bit. At the third
request the packet is already linked into the queue. Both sets of
links are checked at each stop. These probes count only the original
instructions that the emulator executes.

The [discovery tests](../tests/diff/test_diff_discovery.py) leave less than one
request free in the TX pool. Inquiry, paging and both scan routines
release the frame they just reserved. A separate test supplies an
exchange base above the inquiry response and stops at the assertion
before the device can publish the invalid DMA offset. The [role change
tests](../tests/diff/test_diff_radio_switch.py) model another writer changing the
scan window after publication. Widths 9 through 12 check both sides of
the slot boundary. These are injected conditions.

The [LE connection tests](../tests/diff/test_diff_le_link.py) update an active
supervision timer just before the tick counter wraps. A timeout of 321
units stores 3,210 ms and sets the deadline 321 ticks ahead. The timer
keeps its identifier and remains bound to the same link.

The [TWS clock tests](../tests/diff/test_diff_tws.py) supply a nonzero offset from
an incoming link state. This board has no second radio. The emulator
answers the three halfword reads for the peer clock and phase, including
the 625 µs slot boundary. The instruction bytes and the pointer read from
RAM at `0xe4` are unchanged. This checks the arithmetic in the controller.
Communication with a second device remains untested.

The [SPI tests](../tests/diff/test_diff_bus.py) first check that `spi_open(0)`
rejects the missing board route before touching any pins. A separate
test supplies group A at the `spi_group` boundary for SPI0, as it does
for group B on SPI2. It runs `spi_open` through the actual multiplexer
table and checks that only bits 16 and 17 of `IO_MAP0` are cleared.

The [Classic transmit tests](../tests/diff/test_diff_radio_tx.py) switch DMA banks
between the two toggle reads in both directions. Neither packet leaves
its queue until a stable snapshot. A zero slot budget, a reserved LLID
and a TWS control packet each reach the assertion at `0x1e003ac`.
The handler masks interrupts and loops, so the two bytes after that call
remain unvisited.

The [sleep clock tests](../tests/diff/test_diff_sleep_clock.py) start after flash
routing in the board initialization. The stock board selects the
system crystal. The fixture also supplies the low-speed crystal and the
internal RC oscillator.

The [scheduler test](../tests/diff/test_diff_tasks.py) queries the current name
before publishing the first task. The retry still finds an empty slot.
Adding the name offset gives address `0x8`, where the initial RAM copy
contains a zero byte. Both the direct call and the call under an outer
interrupt lock return that address.

The [pool tests](../tests/diff/test_diff_buffer.py) also exercise the two debugger
triggers on release. A bad successor and a block that spans the next
allocation both leave the free list intact. The emulator treats
`trigger` as a no-op and continues to the unlock. A debugger on hardware
may halt at that instruction.

## Selectors with a fixed range

* For a [channel configuration request](../bluetooth/signaling.c),
  `host_acl` sets the channel selector to 8 for HID control, 9 for HID
  interrupt and 0 otherwise. At `0x1e11368` a selector of 1 would load
  the RFCOMM channel at `0x1e11cf4` (10 bytes). None of those assignments
  can select it. RFCOMM is a valid choice in the separate outgoing path.
* For [inquiry reception](../bluetooth/inquiry_rx.c) in `classic_rx_irq`,
  the comparison at `0x1e24f80` needs action 2 to reload the inquiry at
  `0x1e24f86` (10 bytes). The path through `0x1e24f16` carries 0 or 3.
  The other predecessor assigns 1 at `0x1e24f72`. Retries go straight
  to `0x1e2533a` or `0x1e25330` and skip the reload.

## Nonblocking sends and empty registration tables

Every caller of the [queue sender](../kernel/queue.c) passes zero ticks, and
this image has no wait routine there. The factory image inlines one. At RAM PC `0x1d7c` the prologue prepares that zero
and stores it at `sp+8`. A full queue returns immediately. The two spans
`[0x1dc0, 0x1e60)` and `[0x1eb0, 0x1eba)` account for 170 bytes of
timeout and suspension logic. The [preemption tests](../tests/diff/test_diff_context.py)
can suspend a reader, but a blocked reader cannot change the sender's
timeout.

Three loops in [app_core](../control/app_task.c) call initializers from
the [ordinary, module and late tables](../linker/init.ld).
Each table has identical start and end addresses in the SI image.
Their three four-byte call sites at `0x1e2c764`, `0x1e2c77a` and
`0x1e2c790` stay unvisited. The same applies to 28 bytes of
[static timer dispatch](../kernel/timer_list.c) at `0x1e2a796`
and 52 bytes of [synchronous TWS calls](../bluetooth/tws_call.c).
The static timer table starts and ends at `0x4f74`, and both TWS call
bounds are `0x1e2972c`. Dynamically registered timers use a separate list.

## Fixed clock names

Each inlined [clock query](../driver/clock_lookup.h) compares names until
the first match. To check a row in the disassembly, follow the return
from ROM `strcmp` at `0x1127b8` to the listed PC. At that call both
arguments point to the same string in the table
at `0x1e14578`. The offsets in the second column are decimal.

| Caller | Name and offset | PC after matching call | Unvisited bytes |
| --- | --- | --- | ---: |
| `dongle_transition` | sys +80 | `0x1e03508` | 112 |
| `app_core` (ADC startup) | lsb +68 | `0x1e2c4ca` | 102 |
| `tick_start` | sys +80 | `0x1e2ebf4` | 110 |
| `tick_restart` | sys +80 | `0x1e2e8a2` | 110 |
| `tick_resume` | sys +80 | `0x1e2ea92`, `0x1e2eb24` | 220 |
| `nor_enter` | sys +80 | `0x73a` in RAM | 110 |
| `charger_start` | timer +240 | `0x1e0c7e0` | 72 |
| `timer_clock_start` | timer +240 | `0x1e2a8dc` | 68 |
| `timer_clock_restart` | timer +240 | `0x1e0ca26` | 68 |
| `spi_set_rate` | spi +72 | `0x1e02880` | 50 |

For [ADC startup](../driver/adc_start.c) only the gap at file offset
`0x2c412` belongs to the clock lookup. The [dongle](../control/dongle.c)
uses the same `sys` pointer for both arguments on its first comparison.
The [missing charger descriptor test](../tests/diff/test_diff_charge.py) reaches
the call to `cpu_assert_debug` at file offset `0xc808`. The two-byte
branch after it never executes because the assertion loops with
interrupts masked. The **1,022 bytes** in the table cover
later comparisons and alternate rate selections.
Changing a clock rate leaves the name and the matching branch unchanged.

## Heap page adjustments

The [page helper](../kernel/heap_internal.h) recognizes zero and
`UINTPTR_MAX` as special requests for the bottom and top pages.
[Heap initialization](../kernel/heap.c) uses both. The two inlined calls
in `take_block` pass addresses inside the arena. With a valid free list
these addresses are positive and page-aligned. The lowest possible
address is `0xf000` (480 stack pages of 128 bytes each) or `0x20f000`
with the [MMU](../kernel/mmu.h) enabled. The virtual limit is `0x230000`.
Thus the signed tests at `0x1e2e452` and `0x1e2e498` cannot select the
sentinel paths. They account for 4 and 60 bytes at file offsets
`0x2e3ae` and `0x2e3e2`.

[Heap release](../kernel/heap.c) passes `-spare` only if
`spare > 0`. At `0x1e2e2ee` the increment is always negative and
selects the unmap call. The three allocation paths at file offsets
`0x2e232`, `0x2e24a` and `0x2e25c` account for 14, 6 and 36 bytes.

## Control flow and data invariants

### Control flow at reset and task entry

The checker decodes all direct and switch targets. All 109 calls of
`cpu_assert_debug` are followed by two-byte return guards. The handler
locks interrupts and branches to itself. Neither it nor the call to
`context_start` returns to its guard. The [HCI](../tests/diff/test_diff_hci.py) and
[host](../tests/diff/test_diff_host.py) tests decode their guards and trace the
handler to the locked state. No PC is assigned to make a guard run.

The first task starts at the address restored by RTI. The 26 bytes at
`0x1e2ecba` after it are tested [in isolation](../tests/test_context.py).
The four RAM slots between functions account for eight bytes. In the
[reset routine](../kernel/reset.S), two empty regions give zero repeat
counts, skipping four bytes at `0x1e000ea` and two at `0x1e0011e`.

### Allocation and transfer conditions

* The [mass-storage worker](../usb/mass.c) holds the mutex while it
  executes a command. Every nonempty [batch](../usb/transfer.c) stages its
  sector count and sets `MASS_READY` before the test. No other writer clears
  it during that interval. The two six-byte fallbacks are at `0x1e01332`
  and `0x1e01412`.
* [MMU initialization](../kernel/mmu.c) sets `mmu_enabled` and disabling the
  hardware leaves the software flag set. Before initialization the
  [empty-range tests](../tests/diff/test_diff_memory.py) reach four physical base
  calculations in `mmu_unmap`, `mmu_extend`, `mmu_trim` and `mmu_move`.
  Only `mmu_map` still skips the two bytes at RAM PC `0xdbc`. It rejects
  empty requests before selecting a base and needs free pages for any
  nonempty request. The page pool has no capacity before initialization.
* [Packet pools](../bluetooth/packet_pool.c) round the base up to a word.
  DMA packets are aligned or absent. The controller and LE event pools
  start at the fixed nonzero addresses `0xe5ac` and `0xefd8`. Four
  assertions cover the contrary cases.
* [LE allocation](../bluetooth/le_service.c) halts on failure before returning
  to its caller. [Transmit allocation](../bluetooth/bulk.c) waits
  for a free buffer. Six LE and two transmit callers check for a null
  result. Only the four-byte calls count here, as the return guards are
  already included above.

### Packet sizes and ownership

Each of the first four cases accounts for a four-byte assertion call.
The guards following the calls are accounted for under control flow.

* The [HCI command encoder](../bluetooth/hci.c) checks the packet length
  after writing the fields. A command that fits the 256-byte array cannot
  reach the call at `0x1e17e24`. The [word-array test](../tests/diff/test_diff_hci.py)
  checks all 63 words, the count byte and the three-byte header, filling
  the array exactly. The controller's receive limit is a separate check.
* The sole caller of [send_response](../bluetooth/le_receive.c) uses
  the fixed format `c08c04`. Its 12 bytes fit in the 48-byte control
  packet with room for the opcode. This excludes the call at `0x1e1b4e8`.
* [AFH](../bluetooth/afh.c) uses one bank per frame. Under serialized
  allocation and release, a frame without a bank always has one available.
  The [ownership test](../tests/diff/test_diff_afh.py) visits all 34 assignments of
  zero to three frames to three banks and reapplies maps while all banks
  are occupied. The call at `0x1e22942` would require a fourth owner or
  stale assignments.
* Both checks in [tws_send_pending](../bluetooth/tws_transmit.c) branch
  to `0x1e29020` for an unexpected header type. The [packet builder](../bluetooth/tws_transfer.h)
  always sets `SYNC_DATA`. The fragment and acknowledgement updates
  preserve this field.
* [Receive allocation](../bluetooth/bulk.c) clears `audio` and the
  [ACL receiver](../bluetooth/acl_receive.c) sets it to 1 for audio.
  The two-byte jump at `0x1e1f4fe` in [disconnect](../bluetooth/lmp_release.c)
  requires a third value. The [release tests](../tests/diff/test_diff_lmp_release.py)
  also disconnect with one audio packet pending and one in the radio queue.

### Names and USB selectors

The [current task name](../kernel/task_config.c) is a configured name or the
address of the name in a valid task record. Even a null task yields
address 8. The event and timer callers cannot get a null name. The
[device matcher](../driver/device.c) has a return at the end of its
`UINT32_MAX` loop that would require that many nonzero matching characters.

In [USB mode selection](../usb/mode.c) the branch at `0x1e019cc` rules
out zero before the second test of the same register at `0x1e019d6`.
[USB rumble](../switch/rumble_usb.c) requires a frequency divisible by
four on the high-band path. The remaining offsets from 136 are 0, 4,
…, 28. Each corresponding bit in `0x11111111` is set. The jump at
`0x1e0552c` therefore stays unvisited.

## Wake pin selection

The two [board profiles](../driver/wakeup.c) select PA15 and D+.
[Charger setup](../driver/charger_start.c) adds input 63. For a wider
check, pass each byte value as the pin in a `WakePin` with pull and falling
edge enabled, attributes 2 and channel 2. Use the [wake model](../tests/wakeup.py)
and stop at the first P33 reset write (bit 4 at `0xa0`) as in the
[fault tests](../tests/diff/test_diff_memory.py). Of the 256 values, 45 configure a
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
  requests reset. A separate [delayed reset test](../tests/diff/test_diff_wakeup.py)
  reaches this instruction. See the [known differences](verification.md#known-differences)
  for the line that each image routes then.

## Home and the shutdown exit

The [power button test](../tests/power_button.py) reaches the live
shutdown path. The following bytes still have no observed execution.

* At `0x1e02f1c`, [gamepad_sample](../input/gamepad.c) reads the same
  fixed Home state as the Bluetooth task. The branch at `0x1e02f20`
  skips 12 bytes at `0x1e02f22` that set the Home button and wake flag.
* At `0x1e0c15e`, `bluetooth_task` calls
  [board_home_released](../driver/buttons.c) at `0x1e03db8`. That routine
  always returns 1. The 14 bytes at `0x1e0b646` implementing the alternate
  1,000-tick wait require a zero result. Home arrives in Main's SPI
  payload. The active-low input on PA15 is sampled separately.
* At `0x1e0c198`, the task calls [shutdown_power_off](../driver/shutdown.c)
  in RAM. The two-byte loop at `0x1e0c19c` would require that call to
  return. The callee repeats its power-down request until the supply is
  lost or the chip resets.

The two-byte branch at RAM PC `0x396` begins another retry after
the P33 reset request on attempt 101. The [delayed-supply test](../tests/diff/test_diff_power_cycle.py)
now resumes at the end of the first reset transaction. It executes
that branch and checks a second reset request on attempt 102.
