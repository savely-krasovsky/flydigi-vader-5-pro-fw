# Verification and coverage

[SI 3.6.0.5](../README.md)

## Verify both builds

After [setting up SI](../README.md#tools-and-reference) and
[Main](../../main/README.md), run this command from the repository root.

```sh
make -j8 diff TARGET=si
```

This selects the SDK build. It runs the unit, Main interoperation and
development tests, compares the factory layout, boots the layout and
application images and runs both differential suites with ordered RAM
observations. It also compares the ordinary application and development
images byte for byte and boots a separate expanded development image.

[pytest](../tests/pytest.ini) runs all of them. `T=` names a file and `K=`
selects tests by name. This compares the records and nothing else:

```sh
make diff TARGET=si T=vm K=writes
```

Tests name the code and data of the SI by symbol and field, such as
`at("controller_memory", "state.vm.next")`. [addresses.py](../tests/addresses.py)
reads the fields from the debug information of each ELF, and each emulator
finds the address in its own image. In the factory image these names come from
the ELF of the tag `si-reconstruction-v1`, whose code and data have the
addresses of the factory image. A number stands for a register, a
mask ROM function, memory that the test itself fills, or a claim about the layout.

Both links also run the [stick sweep](../tests/diff/test_diff_axis.py) on all
65,536 signed byte pairs and the [rumble sweep](../tests/diff/test_diff_rumble.py)
on each 16-bit field separately for both transports. The independent
application runs [Classic startup](../tests/diff/test_diff_classic_start.py)
through the RX and clock interrupts in sequence. These extra checks
do not contribute to the differential case counts or execution map.

The final check reconstructs both flat files from their respective ELFs,
checks the reference and ELF hashes recorded by each suite and compares
the names and case counts of the shared test groups. The component probes
must be present only in the layout run. In each run, every mapped code
range must have at least one executed instruction, even after excluding
the extra bytes from the isolated TWS queue.

In `si/out/sdk/regions.json`, `verified_traces` gives the results for
`layout` and `application`. Each has separate `all` and `without_tws_queue`
counts. The [coverage report](../research/coverage.md) accounts for the
remaining unvisited instructions. The shorter `regions` target only
analyzes the layout and component run.

## Test the independent application

After obtaining the reference and [setting up Main](../../main/README.md),
run the standalone suite from the repository root.

```sh
make -C si -j8 practical
```

This builds `application.bin` and runs unit tests and ARM interoperation
on its ELF. It also compares the flat image with the original from reset,
including [ten ARM output transitions](main-link.md#wireless-startup),
[four Classic HID and reconnect sessions](main-link.md#classic-hid-and-reconnection)
and [an LE profile update with live touches](flashplay.md#using-a-profile-from-main).
It checks [SPI replies](main-link.md) and [XInput timing](main-link.md#sampling-on-xinput-ticks).
The XInput configuration test checks the IRQ delay, both motor idle
counters and the report count at 27 arrivals across the first two active
ticks. These timing checks run separately from the differential case count.
The suite also exercises direction and normalization for all 65,536 signed byte
pairs and runs the differential suite with ordered RAM checks enabled.
It omits the eleven component probes that call internal stages of the gamepad
loop, marked `stage`. The complete loop runs as linked.

`si/out/sdk/application-execution.json` records the input hashes, call
counts by comparison and the union of factory instruction bytes visited
in these comparisons. `mapped_bytes` gives the instruction denominator
from the [factory map](../tests/factory_code.py). Each entry in `areas`
reports its byte count, visited bytes including parallel slots, and
`unvisited_ranges` as half-open file offsets. See the [gap analysis](../research/coverage.md#standalone-application).
Unit tests, ARM interoperation and extra flat-file boots contribute no
bytes to this total. The layout and component suite keeps its own
`execution.json`. Both reports separate the additional bytes reached by the three
[isolated TWS transfer tests](classic.md) under `isolated_tws_queue`.
The standalone report also checks [reviewed execution limits](../research/coverage.md#bound-for-this-configuration)
against the actual trace. Both reports describe emulator coverage.
They do not measure functional completeness or hardware safety.

## Compare the linked code

`match` checks whole functions, objects and registered groups against the
application. The address, length and every byte must agree. Function and
object lengths come from the linked symbol table, excluding any space
between bodies. Every entry in the [comparison map](../tests/factory/layout.map)
is marked `exact`. Only the comparison and research tools read the
expected ranges. The build computes addresses independently.
The build reports code and data separately in `si/out/matches.json`.

With `SDK=1`, `match` also flattens the layout ELF by load address. It
checks all 217,948 positions, including gaps and zero-filled storage.
The `flat_image` record in `si/out/sdk/matches.json` reports the rebuilt
SHA-256 and the matching and differing byte counts. It also checks the
24,980 bytes loaded into RAM at reset,
beginning at file offset `0x2f1c8`. A difference anywhere fails this test.
The independent application has its own section order.

When a comparison binds a pointer to a linked symbol, the [emulator](../tests/machine.py)
uses the linker's symbols to identify the profile. The component link has
no RAM copy. The independent links define `__relocate_cfg`. The factory
layout always requires the original pointer value, even if the ELF has
been renamed. On the other links only the explicitly bound fields may
refer to relocated symbols.

In SDK mode, `match` also builds `layout.bin` and compares that file with
the reference using `cmp`. This catches a stale binary even when the ELF
is correct. For a quick identity check after fetching the reference, run

```sh
make -C si SDK=1 match
```

`diff` compares the layout link and factory PI32v2
implementations in separate memories with identical initial conditions.
The harness models I/O, flash records, task messages, reset and selected
upload callbacks. It compares the bus setup inside the factory
startup routine, transfers truncated at every byte boundary, spurious
interrupts, malformed requests and pin changes. The emulator delivers IRQs
through the PI32v2 vector table. The BR23 interrupt attribute gives the
handlers their hardware calling convention. SPI DMA requires word-aligned
buffer addresses. Only the DMA objects carry that alignment. A match covers the observed state and ordered
calls for those cases. It says nothing about interrupt timing, the code
behind a modelled call or the number of source bytes recovered.

The whole-file summaries use the 217,948-byte application as their
denominator. `matches.json` separates code and data in matching ranges.
`execution.json` records the distinct factory instruction bytes reached by
the passing comparisons. Both files go to `si/out` by default and to
`si/out/sdk` with `SDK=1`. The [instruction coverage](#instruction-coverage-by-area)
percentage uses only mapped instructions as its denominator. These figures
overlap and do not establish equivalence outside the tested cases.

A PI32v2 parallel pair produces one trace PC. The [trace decoder](../tests/trace_slots.py)
counts both slots, once each, even if a second slot also occurs as a trace
PC. `pc_bytes` retains the earlier measure based on the first instruction
at each PC. `parallel_bytes` counts the additional bytes. Their sum is
`instruction_bytes`. The trace precedes predication, so reaching an
instruction in a conditional block does not prove its side effects ran.

The test targets [stage a local copy](../tools/emulator.py) of the pinned
emulator under `work/si/test-cpu`. The JieLi assembler counts a parallel
pair as one step in a conditional block. Upstream revision `2b37a8b`
counts two and executes the back edge of the flash `memset` alignment
loop even for an aligned destination. A synthetic then/else test checks
both paths and the store's use of the old register. This adjusts the
host CPU model only. The installed package and firmware stay unchanged.

## Parallel workers and RAM observations

Each suite runs its comparisons in four separate processes. `TEST_JOBS` sets
another number. The [report](../tests/diff/execution.py) merges their coverage
before counting distinct bytes. Only the complete suite writes it.

Run `SI_RAM_ORDER=1 make -C si SDK=1 diff` to compare each processor
read and write in selected RAM windows during the same runs. The
[observer](../tests/ram_order.py) checks address, width, direction and value
in order. [Switch subcommands](../tests/diff/test_diff_subcommand.py) cover the input
packet, rumble history, controller and local reply. The SPI address race
checks both byte sampling points and the accesses for each resulting
page. The [user task](../tests/diff/test_diff_user_task.py)
covers the controller, inbox and page workspace. [Main link](../tests/diff/test_diff_link.py)
checks the board, frame buffers, mode, controller state, incoming command
and upload destination. [Rumble sweeps](../tests/diff/test_diff_rumble.py) check the
input and history for both transports. Packet, level and tick tests
also check the controller and board during SPI feedback.
[Flashplay output](../tests/diff/test_diff_controls.py) covers the controller,
mapping and notification delay. Compare the contact scratch buffer
at the send and return boundaries, as the stores to private stack
slots can move relative to the shared state reads. The separate
step-by-step replacement tests still compare the intermediate states
directly. Factory access totals are reported separately from cases
and instruction coverage.

Set `ordered_windows` on a test model to add nonoverlapping, word-aligned
`(start, size)` ranges of physical data RAM. Each window shares its bytes
with the RAM alias and the host. Host setup and snapshots do not generate
processor accesses. The mask ROM models also record the portions of
`memcpy`, `memset` and `memcmp` buffers in those windows. The trace
compares their addresses, lengths and contents in order with the CPU
accesses. A copy records its source before its destination. For a comparison
the trace includes both complete input spans. These counts describe model
transfers, separately from CPU accesses. They do not measure the timing
or individual memory operations inside the mask ROM.

## Stack bytes in controller events

The [synchronous link tests](../tests/diff/test_diff_lmp_voice.py) check the complete
20-byte controller notification on both enqueue and dequeue. The producer
writes the type, source and first payload byte. With identical starting
stack contents all 20 bytes agree. During negotiation the SDK layout
build also matches the original in the unused bytes. In the independently
linked application the caller can leave different words on the stack.
For these events the observer checks the full transfer against the
corresponding CPU's stack on entry and the six assigned bytes. It compares
the position, size and order of each checked transfer between CPUs.
The test reports how many full records differ in the remaining 14 bytes.

The [dispatch test](../tests/diff/test_diff_application.py) fills the producer's
stack with zeroes, ones and a byte sequence before posting through the
real controller entry. The event task clears the consumption flag before
either listener runs. Both the USB and application handlers receive the
same 20-byte record in priority order. With ordered RAM checks enabled,
the only CPU reads of the dispatch record are of its type and the cleared
flag, in both the dongle and idle applications. This bounds the effect of
the differing bytes for these consumers. It does not establish identical
stack contents.

## Instruction coverage by area

Run `make -C si regions` or `make -C si SDK=1 regions` for the layout
comparison, including gamepad stage probes. This additional [survey](../research/regions.py) uses **instruction
bytes** as its denominator. It decodes candidate code ranges, skips inline
switch tables, checks direct and switch targets against instruction boundaries
or ROM, and checks that the factory traces stay within the map. The per-area
exact column counts only instructions inside a fully matched range. Thus
tables embedded in a matched function count toward the image total but are
outside that column. The execution report stores half-open file offsets.

The `C spans` column sums the mapped instruction bytes in original function
ranges with a corresponding compiled C function in this link. A misplaced
function still counts. An import, an absent symbol and an inlined helper
without a separate body do not. Reset, exception, context, interrupt
masking, MMU and clock divider routines with assembly are counted
separately, as are SDK objects and compiler runtime. C code can use
register constraints and inline operations for the target CPU. A C span
can include paths that no test exercises or code that still differs in
behavior.
These counts measure the extent of the mapping. They cannot certify the
completeness of the source. The per-region totals in `regions.json` include
the intersections of C spans with executed and identical instructions.

The `code_range_coverage` record in `regions.json` counts ranges containing
at least one mapped instruction. All 1,350 of these ranges are reached
in the SDK layout run. `complete` counts only ranges in which every
instruction byte was visited. `missed` names any wholly unvisited ranges.
Data and inline tables do not contribute. A single code range can contain
several functions.

The `open_code` list in `regions.json` includes each unmatched code range,
largest first, even if the tests reach every instruction. `size` and
`placed_bytes` include inline tables. `visited` and `instruction_bytes`
exclude them. `different_bytes` counts positions that differ in the
linked bytes, including relocations and tables. It is null when the
address or size differs. Even a single differing byte keeps the whole
range out of the exact total.

## Account for the whole file

The same target writes a disjoint `file_inventory` in `regions.json`.
For the SDK layout link the six categories account for all 217,948
bytes in the original application. Exact bytes can only come from
complete matching ranges.

| Factory file content | Bytes | In exact ranges |
| --- | ---: | ---: |
| Instructions within function ranges | 188,444 | 188,444 |
| Inline switch tables | 2,398 | 2,398 |
| Other data in comparison ranges | 22,309 | 22,309 |
| Zero-initialized objects in the RAM copy | 128 | 0 |
| Between RAM functions in the instruction map | 8 | 0 |
| Remaining bytes outside the instruction map | 4,661 | 0 |
| Total | 217,948 | 213,151 |

The last three groups include half-open file offsets and counts of
nonzero bytes. The reset vector copies 56 zero bytes to the scheduler
and 72 to radio objects. The ELF provides 97 of these bytes. The image
builder fills 31 bytes in `SHT_NOBITS` sections. The three alignment
bytes after the active sniff count stay outside the object total.
The four gaps between RAM functions contain five nonzero bytes and remain in the
188,452-byte instruction denominator. The remaining 4,661 bytes are
all zero. The `unassigned_data.parts` field gives file ranges for the
64-byte debug guard, the 4,480-byte window between allocator state and
clock limits, and the other 117 bytes. The [independent link](building.md#independent-application)
uses the window for private data. The [layout tests](../tests/test_layout.py)
check the guard and the position of the code that follows it. Zero contents alone do not
establish the purpose of a span or make it available for other uses.

Without the SDK, 6,922 more instruction bytes and 1,761 more data bytes
fall outside comparison ranges. The file size and instruction denominator
stay the same across both profiles.

## Factory image identity

All 1,697 SDK layout ranges match. The entire `layout.bin` matches the
[reference SHA-256](../README.md#tools-and-reference), including the 4,797
bytes outside those ranges. The `differences_by_section` object and
`differences_outside_sections` list in `flat_image` are both empty.

To check the file geometry independently, run
`readelf -lW si/out/sdk/layout.elf` and order the six `PT_LOAD` segments
with nonzero file sizes by physical address. Subtract the flash base
`0x1e000c0` from each address to obtain the file offsets.

| Offset in the application | Bytes from ELF | Zero bytes to the next segment |
| --- | ---: | ---: |
| `0x0` | 192,966 | 2 |
| `0x2f1c8` | 20,140 | 12 |
| `0x34080` | 13 | 27 |
| `0x340a8` | 120 | 4 |
| `0x34124` | 104 | 4,480 |
| `0x3530c` | 80 | 0 |

The six segments supply 213,423 bytes. The image builder fills the
remaining 4,525 bytes with zeros. These include 31 of the 128 bytes
in zero-initialized RAM objects and 4,494 of the 4,661 remaining bytes
outside the instruction map. The other 167 bytes are in the segments.

The variable-name clock query and eight out-of-line SDK adapters run in
the [component link](building.md), preserving the original fill between
functions.

The [ACL dispatcher](../bluetooth/host_acl.c) matches in all 9,630 bytes.
Its seven inline switch tables occupy 216 bytes. The
[serial tests](../tests/diff/test_diff_serial.py) cover full and partial blocks,
saved errors, checksums and the completion deadline at the 101st delay.
The [GATT tests](../tests/diff/test_diff_gatt.py) exercise descriptor lookup and
the characteristic responses. See the [LTO scheduling notes](building.md#acl-dispatch)
for how the compiler output is arranged.

The [Classic receive loop](../bluetooth/radio_rx.c) matches in all
1,454 bytes. It has 30 direct calls. The [RX tests](../tests/diff/test_diff_radio_rx.py)
exercise both bank orders, partial ACL packets and power requests at all
four retry intervals, including changes of direction.

The [gamepad loop](../tests/diff/test_diff_gamepad.py) matches in all 8,400
bytes, including 162 bytes of inline tables. All 102 direct calls and
seven tables agree. The feedback tests check all 256 source bytes,
both modes and all four button transitions. Press tests use the low
five bits of the index. Held shifts above 31 produce zero.

The [Classic RX interrupt](../bluetooth/classic_rx.c) matches in all
5,998 bytes, including 20 bytes of tables and 185 direct calls. The
[interrupt tests](../tests/diff/test_diff_classic_irq.py) exercise both banks,
synchronization, role changes, test packets, inquiry and timeouts.
The [LTO build](building.md#build-and-test-the-recovered-code) checks
the generated sections and their references before linking.

The [Bluetooth main task](../link/bluetooth.c) matches in all 3,288
bytes. This includes 3,230 instruction bytes and 58 bytes of inline
tables. The [task tests](../tests/diff/test_diff_bt_main.py) compare the event
loop, connection state, report pacing and ordered RAM accesses in the
two layouts. The [build](building.md#build-and-test-the-recovered-code)
also checks register use across USB detach.

All 2,272 bytes of the [HCI host task](../bluetooth/host.c) match,
including 28 bytes of inline tables. Its 59 direct calls have the same
targets and offsets. The [host scheduling pass](building.md#build-and-test-the-recovered-code)
keeps the mailbox case order and the stack slots for the reply pointers.
[Host tests](../tests/diff/test_diff_host.py) exercise startup, stop, ACL ownership
and event delivery from a waiting task.

Both Classic link dispatchers match in full. The
[outgoing handler](../bluetooth/lmp_master.c) contains 1,036 instruction
bytes and 84 bytes of inline tables. The [incoming handler](../bluetooth/lmp_slave.c)
contains 1,882 instruction bytes and 66 bytes of tables. Each keeps the
decoded fields live across transitions using empty register constraints.
The [build](building.md#build-and-test-the-recovered-code) runs a separate
link-time optimization pass for each dispatcher.

All 4,346 bytes of the [Switch dispatcher](../switch/subcommand.c)
match. A six-to-five branch weight on the transport choice preserves
the order of the reply paths. The [link event sender](../bluetooth/link_event.c)
matches all 112 bytes with a [stack-relative argument cursor](building.md).

The [two center modes](../profile/tick.c) share the call to `track_clamp`.
All seven inline tables in the input loop start at the original offsets.
The 102 direct calls visit the same targets in the same order, counting
repeated calls. Testing the track index before copying expired contacts
in [the output loop](../profile/output.c) restores the full 8,400 bytes.

All 144 bytes of [track_load_step](../profile/step.c) match. The
[predicated drag block](building.md#build-and-test-the-recovered-code)
contains two shifts and two signed divisions. The [track tests](../tests/diff/test_diff_track.py)
exercise all 256 duration values and trace both hardware divisions for a
zero-duration drag. Other step types skip the entire block.

Both [wireless](../switch/rumble.c) and [USB](../switch/rumble_usb.c)
rumble decoders match in full. The wireless decoder tests the history
preset before the packet rewrite. Volatile reads preserve the
sampling order. Empty register constraints keep the sampled values live
without emitting instructions.
`make -C si SDK=1 diff-sweeps` sweeps the wire fields.

## Static comparisons

The SDK report has an empty `open_code` list when every range matches.
The following fields appear only for open C ranges.

For C functions linked at their original addresses, `calls` compares
PC-relative call destinations in address order. `original` and `built`
count call sites. `shared` counts common destinations with repetitions,
`ordered` is the length of their longest common subsequence and
`same_offset` counts calls to the same address at the same byte offset.
The scan skips jump tables, indirect calls and tail jumps. These static
measurements help locate changes in inlining or block order. They do
not establish execution order, behavioral equivalence or a byte match.

For equal-size C functions at their original address, `instructions`
compares instruction forms at each byte offset. `same_form` requires the
same PI32v2 instruction ID, and `identical` also requires identical bytes.
`register_only` counts differing instructions where every changed bit
belongs to a single general-purpose register field or to several such
fields. `register_bytes` counts the byte positions changed in these
instructions. Immediate values, register masks, pair fields and jump
tables never count as register changes. In particular, a change in an
operand can alter the result or the values left on the stack even if
the opcode and all immediate values agree.

Use `exact_visited` for the intersection of the two checks across all
providers. The `gaps` list groups unvisited instruction bytes by original
link range, with half-open file offsets in `ranges`. It lists open ranges
first, largest gaps first within each group. A null section marks bytes
between ranges. Inline tables and other data never appear in this list.
An unvisited instruction may be unreachable, for instance after a fatal
assertion. Inspect its incoming branches before adding a test.

## Factory instruction map

The map contains 188,452 candidate instruction bytes and 29,496 other bytes,
including 2,398 bytes in jump tables. It is a static estimate. Padding and
unreferenced code can decode, and indirect targets can be missing. It differs
by 350 bytes from the PASS262 decoded union. No PASS262 total or boundaries
are used to construct it.

| Factory area | Instruction bytes | Share of mapped code |
| --- | ---: | ---: |
| HCI controller, LE and Classic through the TWS handlers | 69,370 | 36.81% |
| HCI host and profiles | 16,890 | 8.96% |
| Radio and clock support | 4,848 | 2.57% |
| Pairing libraries | 5,310 | 2.82% |
| Kernel, RAM drivers, system services and C runtime | 29,826 | 15.83% |
| Shared utilities | 4,690 | 2.49% |
| Board, USB and storage | 57,518 | 30.52% |

These groups describe location and purpose. They cannot establish authorship
or how much an unmodified SDK can supply. The controller band starts with
the HCI encoder at `0x1e17c10` and ends before tables at `0x1e2972c`.
Constants, including the Classic authentication data, are excluded. The
host band runs from the HCI startup state machine at `0x1e0f6be` to the
runtime helpers at `0x1e139fc`. It includes product-specific code. The
board region also contains vendor drivers.

## Published experiments

[AltMugen's PASS262 notes](../research/PASS262.md) describe the external
workspace. The checkout at `c17d300` preserves the contribution as received.
`make -C si audit` checks every range against the factory application,
checks the source hashes, compiles each experiment separately and links
the 92 named symbols for comparison.
`si/out/research/inventory.json` lists competing definitions and unresolved
names with their source paths.

* All 565 disjoint range hashes agree with 21,902 bytes in the reference.
  92 rows covering 3,702 bytes identify available source files. The remaining
  473 rows covering 18,200 bytes have no public source binding.
* All 92 named symbols match byte for byte after normal relocation. Of the
  3,702 bytes, 1,210 come from maintainable sources, 936 from typed sources
  and 1,556 from low-level compiler experiments. These are isolated links
  with fixed addresses for their dependencies. No complete subsystem or
  execution coverage follows from this result.
* 91 maintainable, 115 typed and 22 direct experiments compile for PI32v2.
  Four more units are host models. Of 596 global names defined on target,
  145 have competing definitions. Six variants implement
  `board_dispatch_native`, with different command sets.
* 365 external names have no provider across the target objects. These include
  aliases for the same RAM, ROM entry points, hardware, callbacks and test
  boundaries. The count does not say how many functions remain to write.

A reference hash verifies the input. A compiler match requires comparing
linked code at the correct address. A behaviour test needs a separate check
of the observable results and side effects. None of these measures can be
added to another. The external mixed link and execution totals have not been
reproduced by this audit.

For the missing inputs and the scope of the historical replay scripts see
[the audit notes](../research/README.md).
