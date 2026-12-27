# Vader 5 Pro SI 3.6.0.5

SI is the AC695X (BR23, PI32v2) companion that Main talks to over SPI. The
application starts at `0x1e000c0`. The offline build boots from reset in
the emulator. The reconstruction is incomplete. Production builds, updates
and hardware tests do not use this directory.

## Tools and reference

On Linux x86-64 with curl, tar, patch, Make, GCC and Python 3.11 or newer,
run from the repository root.

```sh
sh si/tools/setup.sh
make -C si venv
make -C si reference
make -C si audit
```

The first command installs JieLi's Linux tools 20260730.1 in
`work/toolchain` and verifies both the archive and the compiler. The virtual
environment under `work/si` is for tests and analysis. No SDK is needed for
these commands. For the register and ROM names see the
[BR23 SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23).
The ROM addresses for copying, comparing and clearing memory agree with
the experiments. The precise SDK build is unknown.

Only `reference` fetches the
[factory container](https://github.com/AltMugen/flydigi-vader-5-pro-stock-firmware/releases/tag/stock-7.2.2.8).
To supply a local copy instead, pass `UFW=/path/to/si_chip_V3605.ufw`.
The original member is `app/firmware/bin/controller/f5/5.0/si_chip_V3605.ufw`
in Space Station 4.2.2.3. The script checks the container before running
[jl-misctools](https://github.com/kagaimiq/jl-misctools) and keeps just
`work/si/app.bin`. Both files belong to their respective owners. Keep them
outside version control. To skip extraction, pass `REF=/path/to/app.bin`
to `audit`, `diff`, `practical` or `match`.

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| UFW | 355104 | `4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53` |
| Application | 217948 | `a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c` |

## Standalone application

After `setup.sh` and `venv`, build and run the flat application with no
factory files. These targets select the pinned BR23 SDK libraries.

```sh
make -C si image
make -C si check-image
```

The [two-pass link](tools/place.py) resolves the application from the
recovered modules, runtime and SDK. Only mask ROM calls, hardware and shared
RAM addresses remain external. The [image builder](tools/image.py) checks for
unresolved symbols, absolute imports into application flash and overlapping
loads. It places
the ELF segments by physical address and clears gaps, including the beginning
of RAM. The output `si/out/sdk/layout.bin` is a 217,948-byte raw program
for offline tests. It has no update container or hardware validation.

The RAM copy contains 18 zero-initialized scheduler and radio sections
(128 bytes). Their ELF type is `SHT_NOBITS`. [Reset tests](tests/diff_reset.py)
start with dirty RAM and verify each object against the original at the
kernel handoff. The boot test checks the corresponding bytes in each flat
image. These objects have no load bytes of their own and remain outside
the exact range total.

The [boot test](tests/image_boot.py) executes only the flat file. It uses ELF
symbols for breakpoints and checks. It boots eight times with simulated ROM,
peripherals, trims and populated VM records. Each run exercises HCI startup,
four Main transactions and forty gamepad frames. Run `make -C si compare-image`
after `reference` to compare with a second CPU running the original. The test
checks peripheral activity, HCI and SPI traffic, input and LED frames, and
selected RAM windows. It checks relocated pointers against the expected
symbols on both CPUs. See the [startup tests](tests/diff_dongle.py) and
limitations below.

`compare-image` also counts equal byte positions in the two flat files,
including coincident zeros. This number depends on placement and includes
partial matches. `make -C si SDK=1 match` measures whole ranges at their
original addresses in the same link. Do not add these counts or infer a
percentage of functional equivalence from either.

For a second build independent of the function map, run
`make -C si IMAGE=application image check-image`. The simpler
[linker script](reconstruction/application.ld) groups modules by subsystem
and writes `si/out/sdk/application.bin`. Building and booting this file
requires the local toolchain, SDK inputs and emulator. Neither the factory
image nor the two research maps (`layout.map` and `sdk.map`) are inputs.
The event registry computes IDs
over pointers, so both links retain the addresses of the two listeners and
their task name. The same `compare-image` test accepts either build.
For `IMAGE=application` this target also runs [HCI checks](tests/diff_hci.py)
on the independently linked ELF. They compare all 40 command descriptors,
including padding and the terminating bytes of their format strings, and
check the H4 callback table before exercising the transport. Pointer fields
are compared against the corresponding linked symbols. The layout tests
also require the original addresses.

The same target checks the controller worker list and the registered
[Classic RX and clock interrupts](tests/diff_classic_start.py) after
controller startup with RF calibration skipped. It also compares
[LE reservations](tests/diff_le_schedule.py) and [radio commands](tests/diff_le.py).
One connection test replaces the LLData record at the scheduling callback.
The access address and CRC have already been copied at that point. The radio
uses the updated window, interval, hop and channel map.

### Test the independent application

After obtaining the reference and [setting up Main](../main/README.md),
run the standalone suite from the repository root.

```sh
make -C si practical DIFF_JOBS=4
```

This builds `application.bin`, runs the unit tests and ARM interoperation
on its ELF, and compares the flat image with the original from reset.
It checks direction and normalization for all 65,536 signed byte pairs
and runs the differential suite with ordered RAM checks enabled.
The [runner](tests/diff.py) omits the eleven component probes that call
internal stages of the gamepad loop. The complete loop runs as linked.

`si/out/sdk/application-execution.json` records the input hashes, call
counts by comparison and the union of factory instruction bytes visited
in these comparisons. Unit tests, ARM interoperation and extra flat-file
boots contribute no bytes to this total. The layout and component suite
keeps its own `execution.json`. Both reports describe emulator coverage.
They do not measure functional completeness or hardware safety.

## Build and test the recovered code

```sh
make -C si
make -C si check
make -C si check-main
make -C si diff
make -C si match V=1
```

The [BR23 HID project](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/apps/hid/board/br23/Makefile)
uses `-Oz -g`. On the pinned compiler, debug information also affects code
generation. For example, the four [slot mask routines](bluetooth/slots.c)
use a loop test before the first iteration. All 168 bytes match with the
SDK settings. Dropping `-g` moves the initial tests and shortens the routines.
DWARF stays in the ELF for analysis. It contributes no bytes to the match.
The slot scheduler also demonstrates why translation units matter. In one
module the compiler emits a short call from `slot_timer_set` to
`slot_timer_schedule` and a longer one to the more distant `classic_clock`.
Placing every function in a separate section lengthens the first call and
moves the timer entry point out of its original slot.
The compiler uses the HID project's `-pi32v2-enable-rep-memop` backend option
for the native C modules. It enables hardware repeat loops for memory
operations such as copying the USB control state in
[`hid_set_report`](usb/features.c).

Both percentages use the full 217,948-byte application as the denominator.
`match` reports completely identical ranges, with separate code and data
totals in `si/out/matches.json`. `diff` reports distinct factory instruction
bytes reached across all passing comparisons in `si/out/execution.json`.
The measures overlap. Neither estimates how much maintainable source is
complete or proves equivalence outside the tested cases.

A PI32v2 parallel pair produces one trace PC. The [trace decoder](tests/trace_slots.py)
counts both slots, once each, even if a second slot also occurs as a trace
PC. `pc_bytes` retains the earlier measure based on the first instruction
at each PC. `parallel_bytes` counts the additional bytes. Their sum is
`instruction_bytes`. The trace precedes predication, so reaching an
instruction in a conditional block does not prove its side effects ran.

The test targets [stage a local copy](tools/emulator.py) of the pinned
emulator under `work/si/test-cpu`. The JieLi assembler counts a parallel
pair as one step in a conditional block. Upstream revision `2b37a8b`
counts two and executes the back edge of the flash `memset` alignment
loop even for an aligned destination. A synthetic then/else test checks
both paths and the store's use of the old register. This adjusts the
host CPU model only. The installed package and firmware stay unchanged.

The differential suite runs serially by default. Set `DIFF_JOBS=4` on
`make -C si diff` or `make -C si regions` to run comparisons in four separate
emulator processes. Both modes report results in the same order and merge
coverage before counting distinct bytes.

Run `SI_RAM_ORDER=1 make -C si SDK=1 diff` to compare each processor
read and write in selected RAM windows during the same runs. The
[observer](tests/ram_order.py) checks address, width, direction and value
in order. [Switch subcommands](tests/diff_subcommand.py) cover the input
packet, rumble history, controller and local reply. The SPI address race
checks both byte sampling points and the accesses for each resulting
page. The [user task](tests/diff_user_task.py)
covers the controller, inbox and page workspace. [Main link](tests/diff_link.py)
checks the board, frame buffers, mode, controller state, incoming command
and upload destination. [Rumble sweeps](tests/diff_rumble.py) check the
input and history for both transports. Packet, level and tick tests
also check the controller and board during SPI feedback.
[Flashplay output](tests/diff_controls.py) covers the controller,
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

The [synchronous link tests](tests/diff_lmp_voice.py) check the complete
20-byte controller notification on both enqueue and dequeue. The producer
writes the type, source and first payload byte. With identical starting
stack contents all 20 bytes agree. During negotiation, unused bytes can
differ because the two callers leave different words on the stack.
For these events the observer checks the full transfer against the
corresponding CPU's stack on entry and the six assigned bytes. It compares
the position, size and order of each checked transfer between CPUs.
The remaining 14 bytes are not claimed as identical across those calls.

Run `make -C si regions` or `make -C si SDK=1 regions` to break both results
down by area. This additional [survey](research/regions.py) uses **instruction
bytes** as its denominator. It decodes candidate code ranges, skips inline
switch tables, checks direct and switch targets against instruction boundaries
or ROM, and checks that the factory traces stay within the map. The per-area
exact column counts only instructions inside a fully matched range. Thus
tables embedded in a matched function count toward the image total but are
outside that column. The execution report stores half-open file offsets.

The `C spans` column sums the mapped instruction bytes in original function
ranges with a corresponding compiled C function in this link. A misplaced
function still counts. An import, an absent symbol and an inlined helper
without a separate body do not. Reset, exception, context and MMU
assembly, SDK objects and compiler runtime have separate totals. A C span
can include paths that no test exercises or code that still differs in
behavior.
These counts measure the extent of the mapping. They cannot certify the
completeness of the source. The per-region totals in `regions.json` include
the intersections of C spans with executed and identical instructions.

The `open_code` list in `regions.json` includes each unmatched code range,
largest first, even if the tests reach every instruction. `size` and
`placed_bytes` include inline tables. `visited` and `instruction_bytes`
exclude them. `different_bytes` counts positions that differ in the
linked bytes, including relocations and tables. It is null when the
address or size differs. Even a single differing byte keeps the whole
range out of the exact total.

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

The default target builds `si/out/component.elf` from the C and
assembly modules and the pinned compiler libraries. It needs no factory
files, research experiments or SDK. It places code at
a separate address for testing. [imports.ld](reconstruction/imports.ld)
lists fallback services for builds without the SDK. [rom.ld](reconstruction/rom.ld)
defines mask ROM and shared memory addresses. The test CPU traps on an imported
flash service unless the test explicitly models its effects. A matched caller can still refer to an
unimplemented service at its known address. The linker owns one controller
workspace at `0x7310`. [controller.h](reconstruction/controller.h) describes
the known fields and exposes the workspace address to packet writers.
[ram.h](reconstruction/ram.h) defines its word-aligned storage for tasks
and checks the field offsets. Both use the same `controller_memory` symbol.

For a module with short internal branches the layout places the entire
compiled text section at once. It maximizes the number of function starts
at their original addresses. Ties favor more bytes in same-size functions
at those addresses, then the first candidate. Only ELF symbols and the
range map enter that choice. The reference is read separately by the
comparison step.

Both links use the R3 toolchain's `libc.a` and `libcompiler-rt.a`.
The linker loads the library members before assigning the BR23 mask ROM
addresses for six C library functions. This keeps the flash implementations
in the image even when calls go to ROM. The layout checks the two archives'
complete linked text spans (602 and 1,828 bytes) including the relocation
from double subtraction to addition. The runtime subtotal is part of the
exact code count. It measures library reuse, separate from both the vendor
Bluetooth SDK and locally reconstructed C.

[Runtime tests](tests/diff_runtime.py) enter these flash functions
directly in both CPUs. Python supplies independent results for overlap,
unaligned memory, string boundaries, binary64 arithmetic and conversions.
The tests also check the R3 result for invalid arithmetic and signed
conversion of very large values. The execution report includes these
direct probes even when application calls use a mask ROM entry instead.

### Include the BR23 Bluetooth libraries

```sh
make -C si sdk
make -C si SDK=1 all check check-main diff match
```

The SDK profile writes to `si/out/sdk`. It uses the AC63 0.4.0 release and
the single-curve [micro-ecc](https://github.com/kmackay/micro-ecc/tree/2bc81fd84556f01768f37fa60e85f2187ac00c8a)
interface. The [build rules](sdk/Makefile.inc) verify each download by SHA-256
and use JieLi's LTO linker for the R3 core. For an offline build supply
these files under `work/si/lib` before running Make.

| Source | Files relative to `work/si/lib` |
| --- | --- |
| AC63 BR23 | `crypto_toolbox_Osize.a`, `btctrler.a` |
| micro-ecc | `micro-ecc/uECC.c`, `micro-ecc/uECC.h`, `micro-ecc/LICENSE.txt` |

Keep the upstream license with any redistribution that includes the library.
No SDK archive is distributed here. See the [SDK comparison](research/sdk/).

The [SSP](sdk/ssp.c) and [Classic](sdk/classic.c) adapters expose the library
interfaces. The Classic role handlers call the latter during legacy
pairing and authentication. Secure Simple Pairing now selects the association
model and transfers both coordinates in three 16-byte packets. Tests check
355 capability combinations, the acknowledgements on an open ACL link,
all 20 passkey rounds, and accepted and rejected checks in each mode.
The [role handlers](bluetooth/lmp_pair_role.c) also run together. In the SDK
profile neither test ELF requires a service at an absolute address in the
factory application. This says nothing about omitted code with no incoming
references or the position of the routines in flash.

The [key agreement adapter](sdk/curve.c) uses the P-192 build of micro-ecc
with `uECC_SQUARE_FUNC=0`. The [AC63 0.4.0 configuration](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/crypto_toolbox/micro-ecc/uECC.h#L10-L20)
sets both options, even though its compiled toolbox supplies the newer
multi-curve interface. This source revision predates runtime curve selection.
Its three constant sections total 96 bytes. They and 14 complete functions
(564 bytes including the public key adapter) match after linking. The
[layout](reconstruction/sdk.map) leaves the other six entries open.
Several upstream revisions produce the same code in this configuration.

The bare-metal fallback in that release has no entropy source.
The [BR23 port](sdk/br23-random.patch) provides one byte per hardware read
in a build-directory copy of the C source. The downloaded file stays
unchanged. The controller's 24-byte parameter section is linked separately
from `lmp.o` to avoid pulling in stereo audio policy. A loopback test
compares both outputs and the 24 register reads on each CPU.

The link pulls `authentication.o` from `btctrler.a`. Both profiles use
the reconstructed C implementations of the assertion handler, byte order
conversion, controller packet formatting and receive pool allocation.
See `si/out/sdk/layout.map` for library membership.

[The SDK layout](reconstruction/sdk.map) places entire compiler sections.
The linker places the adapters in free space. As in the native modules, each match
requires a complete named function or section at its original address.
The SDK subtotal of 3,802 code bytes and 1,665 data bytes comes from vendor
IR. The same toolbox appears in thirteen releases. This match alone cannot
identify the SDK version. Two arithmetic helpers differ in size and shift
later functions in their section. No space is inserted to compensate.

The [diagnostic formatter](system/diagnostic.c) runs in both builds without
the system library. The serial output is disabled, but `vprintf` still
parses the format, consumes arguments and returns the number of characters.
The [tests](tests/diff_printf.py) check that precision consumes an argument
without truncating a string and that a long long advances the argument list
by two words even though only its low word is printed. All five functions
match the 766-byte diagnostic section. Empty HCI command formats share
the terminator of the formatter's `(null)` string.

The tests compare both sets of four adapter calls against the original
library ABI with synthetic inputs, including the receive pool contents
after each Classic operation. They also check SHA-256 against Python's
hashlib at padding boundaries. The SDK profile uses the same RAM and ROM
definitions as the default link.

### Main and SI

The [link](link/) accepts all seven requests from
[Main](../main/display/board_client.c). See [the protocol](../docs/protocol.md#main-and-si)
for the fields and reset path. The component tests use
[pi32v2-emu](https://github.com/pskillen/pi32v2-emu). The `check-main` target
uses the [Main build tools](../main/README.md) and runs the linked ARM client
against `component.elf` and `layout.elf`. With `SDK=1` it also runs against
the independently linked `application.elf`. Each link starts with fresh
emulators. Both SPI drivers run against a model of GPIO and byte clocks,
including the port and DMA interrupts on SI. It covers both uploads, version,
selection, pairing, display, exchange and polling. The same test follows
the 13-byte Main serial number and the SI version from `board_version`
to two Flashplay notifications. It checks the serial bytes, reversed
version octets and both checksums before the radio send.

For `application.elf` the [scheduled exchange](tests/interop.py) boots SI
into Flashplay and connects a simulated LE peer. On Main, `device_init`
builds a serial number from a synthetic STM32 UID. Only the ARM client
runs, so its settings store is uninitialized and it selects the default
model. The test follows Main's IDENTIFY request to a GATT read of version
7.2.2.8 and checks the serial and SI version notifications in both LE
transmit banks.

Main's `companion_reports_update` builds a 24-byte report from sample
controls, including both triggers and all six IMU words. The ARM client
reads the peer's two motor levels. After subscription, the SI user task
packs Main's input into a direct notification in the second LE TX bank.
The processors exchange 320 SPI bytes across IDENTIFY, three input frames
and two read-only polls with different setup delays. The model connects
chip select edges and individual SPI bytes. The clocks run independently.

The [upload test](tests/interop.py) pauses a colour transfer after the first
24 bytes. An animation can finish while SI waits for the remaining six.
Restarting the colour transfer at chunk zero returns index `0xff` and
resets that transfer. Main stops on this reply. The next attempt sends
both chunks and drives SPI2. Empty uploads leave the bus idle. Main also
polls all four combinations of PA8 and PA9 while USB is active. PA8 takes
priority, independently of the cable state and pairing transport.

Install the repository's formatting tools with
`make venv` at the root for `make -C si format-check`.

[Board startup](driver/board_io.c) reads PA15 after the
[button setup](driver/buttons.c). A low level drives PA14 high and low
for one Timer 1 tick each. Both paths release PA14 as a digital input with
the pulls off. The button driver and [sleep I/O](driver/power_io.c) use
`-O2` to unroll fixed register sequences. Both sleep callbacks match in
full, including the two writes to clear ADC control and the pending bit
set on restore. Button setup configures PR0 before PR1 and reads the
triggers in reverse order. The power switch pins PA8 and PA9 become outputs
during power-off.

The [SPI2 transfer](lighting/led_transfer.c) expands each colour byte
most significant bit first. At 8 MHz a zero uses two high clocks and a
one uses six. The DMA buffer holds the 240 pulses and one final zero byte.
Its word alignment is required by [the DMA driver](driver/spi_dma.c).
The [lighting tests](tests/test_lighting.py) check every channel value
and the ownership transfer through the completion interrupt.

The [board routes](driver/spi_route.c) put SPI1 in slave mode on group B
for Main and SPI2 in master mode on group A for the LEDs. SPI0 has no role
in this driver. Opening it hits the assertion before any pad writes.
[Driver tests](tests/diff_bus.py) also supply group B at the SPI2 route
lookup in both emulators. This exercises the alternate D+/D− output path
without changing the firmware's selection.

The [Main chip-select interrupt](link/bus_select.c) tail-branches from
`0x1e0418e` to [transfer cleanup](link/bus_idle.c) at `0x1e03dfa`. The
input sampler, SPI DMA operations and frame builder share that short-branch
code section. When preparing the [reply](link/exchange.c), the interrupt
samples the right motor before the left. [Link tests](tests/diff_link.py)
advance both levels together once per emulator step. Both implementations
read the left level three steps after the right, including with PA8 and
PA9 pressed together. With input power present, the sample times agree
from report entry. Without it, the rebuilt preamble takes one more step,
so the test starts the producer at the pairing call for that path.
The rebuilt handler also samples input power and, when powered, USB link
state one guest step later. These are emulator steps, independent of hardware
cycle counts.

A separate [SPI sampling diagnostic](tests/spi_sampling.py) changes a shared
field between the two reads. Run it from the repository root after the SDK
build and differential tests.

```sh
PI32V2_EMU_BUILD="$PWD/work/si/emu-build" PYTHONPATH=work/si/test-cpu \
  work/si/venv/bin/python si/tests/spi_sampling.py si/out/sdk/application.elf work/si/app.bin
```

For both command 0x24 and a direct poll, a power transition after 255 steps
from report entry can change byte 10 from 2 (host) to 1 (power only).
If power is already present, a link transition after 259 steps can change it
from 1 to 2. PA8 low brings both boundaries forward by five steps. Without
power, later updates can also change the host status in byte 10, the pairing
code in byte 4 or the motor levels in bytes 12 and 13. Each reply has a valid
checksum at byte 31. The diagnostic currently exits with status 1 for 28
different replies across these deliberately timed changes. The same writes
one step earlier and one step later give identical replies. These diagnostic
cases are excluded from the differential totals.

The [gamepad service](input/service.c) takes a Main sample, updates Home
button timing, motor feedback and inactivity counters, then dispatches
the current report mode. The USB XInput path refreshes the sticks and
report nine times before taking that sample. The [XInput encoder](input/reports.c)
reads right Y, right X, left Y and left X before writing the first report
byte, then samples each trigger just before writing it. The six reserved
bytes are cleared individually. The packet writer sees the workspace
through the address of the incomplete storage type, so the compiler keeps
byte accesses even at an even offset in the shared buffer.
[Endpoint tests](tests/diff_endpoint.py) replace the inputs after each
axis read and each of the 20 byte stores in turn. They check both the
intermediate and published reports. The shared hat byte first
holds a four-bit direction mask in clockwise order. It then takes the
corresponding eight-way value or 15 for neutral. The Switch and Bluetooth
Xbox reports use the buttons sampled by activity tracking. The latter also
keeps both trigger readings across hat conversion and maps the entire upper
half of the hat nibble to neutral. [Loop tests](tests/diff_gamepad.py) replace
the live inputs during conversion and verify which sample is sent. They
also change all four axes after each wireless report byte. Xbox samples
right X after sending both left coordinates to the work buffer. Switch
publishes the first packed byte of each stick before reading Y and uses
the same four coordinates again for the simple report. The tests compare
RAM, USB endpoint data, HCI packets, queued messages and the complete
Flashplay touch report. A four-frame press, hold and release trace checks
the first contact and both motor outputs together. It covers all four
output modes as well as direct input, which skips contact processing
but still drives the feedback binding.

The [scheduled input test](tests/diff_input_loop.py) starts `user_main`
and idle on the PI32v2 scheduler. USB interrupts carry the bus reset,
address and configuration requests. The test clocks 31 bytes of a Main
request, lets the user task finish another tick and clocks the final byte
at each of the six axis and trigger getters.
The SPI1 interrupt publishes the complete sample while the task is running.
For example, interrupting just before left Y produces four XInput packets.
The first still carries the old left X, the second has all four new axes
with the old buttons, and both remaining packets have the new controls.
Interrupting between the trigger getters combines the old LT with the new
RT for one tick. The comparison also follows the mailbox, timer and software
interrupts, clocks out the full SPI reply and completes the SPI2 LED DMA.

The separate [XInput timing diagnostic](tests/xinput_sampling.py) clocks
the last Main byte at fixed instruction counts from the first active timer
interrupt. On this path the first call to `usb_send` runs one emulator
step earlier in the reconstruction. The following button and trigger reads
also move one step earlier. Completing SPI after 6,226 steps gives B in
the factory reports and A in the rebuilt reports. At 6,284 or 6,290 steps
the difference is in LT or RT. The next tick uses the complete new sample.
For the A/B case the reconstruction also sends an extra report on that
tick because it sees a button change. The six adjacent timings agree.
Hardware cycle counts remain unverified. The diagnostic runs outside the
parity suite and exits with status 1 on differences.

```sh
PI32V2_EMU_BUILD="$PWD/work/si/emu-build" PYTHONPATH=work/si/test-cpu \
  work/si/venv/bin/python si/tests/xinput_sampling.py si/out/sdk/application.elf work/si/app.bin
```

In Switch mode the same loop takes two handshake messages from USB OUT
endpoint 2 before the next tick. It consumes the two HID banks on successive
ticks, acknowledges the report mode, IMU and vibration commands and sends
64-byte replies on endpoint 1. When vibration starts, a direct SPI poll still
returns the previous motor levels. The next full Main exchange publishes
the new levels. Interrupting the six motion getters checks how each new
accelerometer and gyroscope reading enters the three-sample USB history.

The loop saves thirteen words and reserves 52 bytes for local variables.
The Flashplay input starts at offset 0, the wired stick snapshot at 16
and the touch report at 24. Switching to direct input releases previously
active contacts. When one or two slots are released, the remaining slots
retain their previous contents. Tests seed the buffer with different
bytes in each position and check all 16 bytes sent to the host.

The [motion mapper](profile/motion.c) uses a single pair of signed
coordinates for the whole frame. The tests trace all seven curve call
sites, including a virtual stick becoming active during the right-stick
curve. Both arguments point into the same 52-byte local frame. An
ordinary binding scales the selected stick. A priority binding can
replace it with a later input and adds its curve bytes as offsets.

The tests inject the [local profile gesture](input/feedback.c) at the
sample boundary. The Main button map does not produce it on its own.
Moving Y below 64 or above 192 latches the gesture until Y returns
to 113 through 143 or the button is released. The upper stop still
refreshes the override even if the level was already 184.
A request to lower an already disabled rumble profile still writes
zero to the byte shared with the Bluetooth command handler. It leaves
the change flag and override alone. Ordered RAM checks include this
write, the mapping, both report paths and the USB endpoint buffers.

The [gamepad service](input/service.c) processes input and dispatches
one report format per pass. In the layout and application links, LTO
combines the motor update, HID report builders, Switch request handling
and Flashplay stages with the input loop.
The component link keeps the individual stage entries for tests that
start between instructions of the factory loop. The differential runner
lists these cases separately. Full service calls use the layout image,
including the mapped contact and motor checks. Counts of visited factory
instructions include both types of tests, with duplicates removed.

[Input](input/) expands eight-bit sticks to the full 16-bit range.
The local stick filter rotates through four samples per axis. After 32
warmup scans SI still learns local endpoints, then replaces the normalized
values with the four Main axes. The SPI interrupt can replace the frame
between any two reads. The [stick tests](tests/diff_stick.py) exercise the
dead zone, travel limits and these mixed samples at the getter boundaries.
The three stick routines share one input section under LTO to preserve six
short calls. The axis getters remain separate and read the live SPI frame.

The IMU history keeps three samples per axis. Tests follow a sample from
a `24` request through the history to the Switch report.

[Lighting](lighting/) holds the 22 power-on
patterns, each with ten RGB frames. The ARM interoperation test decodes
Main's default LGHT record and checks all 320 bytes against the first
bank. It then sends an edited profile through `31` and sends direct colours
through `33`. SI uses the completion pointers in its RAM initializers.
The test checks the stored pattern, all 241 bytes sent to the strip and the
completion IRQ. Creation, waiting and posting run on the target CPU.
The SPI1 interrupt handler for command 33 gets the RTOS interrupt error
when it waits. It continues with the transfer. The completion interrupt
then increases the count from one to two. A task sending a frame consumes
a token before starting the transfer.

The [motor profiles](feedback/profile.c) give the left motor a ten-tick
kick and the right one five ticks before scaling the requested amplitudes.
The [level selector](feedback/level.c) samples the profile once. It writes
the minimum and maximum in that order before sampling the kick counter
and, if needed, the active flag. [Motor tests](tests/diff_rumble.py) change
the profile after the minimum and replace both controls after the maximum.
The [motor tick](feedback/rumble.c) updates the latched levels. Main reads
them through the next Switch exchange. This SI
revision's local motor output function returns immediately. The ARM
test runs ten complete input frames after an amplitude request. It checks
both levels at each frame, then reads the result over SPI. Only the
component link exposes a separate tick for the tests that start inside
the original loop. The [Switch decoders](switch/rumble.c) have
separate USB and wireless acceptance rules. Both channels on a given
transport share a history byte. Wireless tests the original high-band
bytes against five silent pairs. Setting bit zero of the amplitude byte
extends the frequency and activates all five. An active high band suppresses
ordinary low expansion but still allows a preset to update history.
For ordinary expansion SI stores the raw low amplitude, removes its
offset of 64 and then doubles that value.
The history test checks each write, including presets and the silent
value 96. `make -C si diff-rumble` sweeps all 65,536
bit patterns for each two-byte field in isolation. This does not cover
all four-byte combinations.

[Switch reports](switch/report.c) carry button and stick state, charging
indicators and motion history. Report 30 checks the IMU setting before
the first template byte is copied. The tests toggle that setting during
the copy and compare the three motion samples. [Report 31](switch/extended.c)
also carries a 312-byte
[MCU response](switch/mcu.c) and its CRC-8. The [tests](tests/diff_switch_report.py)
check USB and wireless packets, simulate polling and reassemble a synthetic
540-byte NFC tag from two replies of 245 and 295 data bytes. A nonzero
selector requests a single four-byte page, starting at page one.
The [NFC mailbox](switch/mcu.h) holds up to four pairs of inclusive page
numbers before the first fragment. Write status samples the completion
flag before publishing the first response byte. The test flips that
flag during publication and checks each intermediate header change.
The [request handler](switch/request.c) resets the command byte before
the poll count when starting a scan. A poll writes the two fields in
reverse order. A write continuation samples its page and length once
per section, then publishes progress after each tag byte. The tests
replace both fields during a transfer and check where each byte lands.

The same request cases run through the isolated handler and the complete
input loop. The RAM observer follows the MMU mapping of the 100-byte
request between allocation and release. A write reads the payload length
once, before storing page 4 or continuing a section. A separate test
replaces the shared mailbox after the first byte reaches the private
copy. The handler keeps that byte and the original length, then copies
the remaining bytes from the updated mailbox.

The full input loop sends the extended report before acknowledging the
NFC request. The [ACL callback tests](tests/diff_switch_report.py) replace
the request, status counter and read phase during transmission. A read
has already advanced its phase at this point. The handler clears only
the request byte on return. A status query outside scan mode increments
the replacement counter when reporting is enabled. An empty reply sets
the first byte to 0xff, clears the next seven and preserves the rest.

The [vibration receiver](switch/rumble_receive.c) selects the transport
once per packet. Changing the selector during the ten-byte copy never
moves the remaining bytes to a different input offset. The receiver
tail-calls the [motor decoder](switch/rumble_packet.c) across the other
Switch reports. They share one 1,794-byte code section so the linker can
resolve that short branch. The link also includes the traced [allocation
entry point](system/malloc.c) used for the outgoing wireless packets.

[Switch subcommands](switch/subcommand.c) share a 49-byte reply on USB
and Bluetooth. The wireless request includes nine bytes before the report.
The [acknowledgement](switch/acknowledge.c) publishes the input length
before sampling the pending command. Both routes prepare the HID header.
USB places only the reply in the endpoint mailbox. ACL sends the channel
and reply without the H4 packet type.

The [Switch command list](https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering/blob/master/bluetooth_hid_subcommands_notes.md)
identifies 17 operations that SI only acknowledges, including SPI erase
and GPIO read. They use the same generic reply as unknown IDs and can
echo a replacement command. IMU register read receives no reply. The
dedicated handlers keep their own IDs when the next request arrives
during reply construction. In report mode selection, USB publishes the
reply before changing modes. Bluetooth changes modes and raises the
report flag before sending the reply. The two command tables span
`00–38` and `40–52` as in the original. The handler layout still differs.

[Tests](tests/diff_subcommand.py) sweep all 256 command IDs on both routes,
compare the controller state at length publication, input sampling and
handoff to each transport, then exercise pairing, LED and IMU controls
and in-range transfers on the factory and user calibration pages.
On both transports SI reads the low and high SPI address bytes on
instructions 20 and 21 after entry. Replacing the request between reads
can combine the old low byte with the new high byte. The transport stays
fixed while the length is sampled after address publication.

The mode reply copies the payload using the length from its local HID
header. Both routes take the first live button byte on instruction 300.
On ACL, commands `21` and `22` sample the rumble sequence after handing
off their response. Tests replace the byte just before and just after
the read for mode 4 and resume respectively. These are PI32v2 emulator
instruction counts for the tested paths, independent of hardware cycles.
When USB selects standard mode, SI publishes the mode byte on instruction
609. With ACL command `06` and argument `00`, SI sends the reply, calls
`bluetooth_disconnect`, requests the wired link and clears
`disconnect_pending`. It clears `hid_ready` on instruction 448. Tests
inject competing writes on either side of those two stores. The shared
return path can still change the instruction count after the reply by
one or two.

Pairing chooses USB or ACL between length publication and input sampling.
The four wired pairing steps use a separate table. Replacing step 2 with
step 3 or vice versa during the reply copy leaves the sampled step intact.
Only wired step 2 marks the profile for saving. SI then reads the first
two peer bytes separately. Tests replace the address on both sides of
each read. An update between them can produce the vendor marker even
when neither address has that prefix.

Wired step 4 compares each request byte with a stored peer byte, starting
at opposite ends of the addresses. The first two reads occur on instructions
27 and 28, with six instructions between pairs. A mismatch restarts the
address exchange and reads the address again. The first button sample
occurs on instruction 294 in step 3, on 337 for a complete match in step 4
and on 360 plus six per matching byte for a restart.

[Byte transfers](switch/payload.c) preserve the order of the firmware's
address exchange. Wired pairing sends the local address in storage order
and stores the peer from the last byte down. Device info reads the local
address in reverse order on both transports. The tests replace each
address after one byte and check the resulting mixed values.
Ordinary commands choose after sampling inputs. A link change at handoff
can still redirect the rumble prefix. For example, an SPI read can queue
its reply on USB and take the rumble sequence from the ACL frame.
USB reads the requested report mode after handoff. ACL reads it before
sending. Both routes read the HCI state argument after handoff and
the player lights argument before. IMU enable publishes the requested
state, then forces the flag on. Only USB checks for a new disconnect
request between these two writes.

[Control transfers](usb/control.c) stage the smaller of the request length
and the available data. A shorter reply schedules a final status write
after the data packets. [Tests](tests/diff_usb.py) check EP0 status,
busy retries, DMA counts and the registration boundary for the five
interface slots. [HID report descriptors](usb/reports.c) are exposed
at indices zero and three. The report tests compare both byte streams
and parse the HID items to check the 112-bit XInput payload and seven
Switch report IDs with 63 bytes of payload each.

[USB IRQ tests](tests/diff_usb_irq.py) deliver IRQ 9 through the PI32v2
interrupt controller, including register saves and RTI. A host model
enumerates each of modes 10, 11, 12 and 18 using the control DMA buffer.
It verifies the VID/PID and UTF-16 product string, deferred address,
configuration length, report descriptor packets and both control and
interrupt OUT paths. Bus tests vary the enabled and pending masks
independently. Reset requests and scheduler delays are recorded by hooks.
When a callback selects another workspace, the IRQ keeps its original
device pointer but reads the new setup request and interface table.
GET_CONFIGURATION reads the original device state. SET_CONFIGURATION
validates and updates the selected port. A setup filter can also change
the EP0 phase before passing a request to the generic handler. Tests
distinguish requests which keep the filter's choice from explicit stalls.
Any nonzero filter result, even 0x100, bypasses the generic handler.
In that case SET_ADDRESS can use an immediate address supplied by the filter.
For SET_ADDRESS with a nonzero index or length, the handler captures the
address before waiting for the stall handshake. A stepped test overwrites
the pending address as soon as that phase becomes visible and verifies
the original value in FADDR. The normal path samples the setup value
again after publishing the deferred address flag.
After shutdown a pending completion still carries the device offset
from the cleared workspace base. EP0 skips the disabled port.

[Port initialization](usb/mode.c) allocates 104 bytes of endpoint state
and 584 bytes for the control workspace as one heap block. The port tests
start with no workspace or interrupt vector. They exercise HID, mass
storage and both classes together, then verify that disconnect releases
the buffers. The original retains a second configuration builder when
switching from both classes to HID without clearing the table. The test
checks this transition as well as failure to allocate the port block.

[Device events](usb/events.c) select SD slots and handle OTG slave
insertion and removal. Even the HID-only configuration starts the
[storage worker](usb/mass_service.c). The wake callback is installed
only if the storage interface exists. The [event tests](tests/diff_usb_events.py)
check both a fresh HID connection and one that retains a storage interface.
On a fresh connection the tests post messages, run the worker on a
separate stack at the semaphore wait and verify the task is removed.
With a retained interface the dispatcher calls the shutdown service
twice, before and after port release. This test observes both calls at
the service boundary. It does not assume the worker can acknowledge a
second stop. The clock change is recorded at the driver boundary.

The [mass storage task](usb/scsi.c) has a 16-word inbox and uses a
[pair of 2 KiB banks](usb/transfer.c).
[Tests](tests/diff_scsi.py) supply messages at the task wait boundary and
feed bulk packets through the EP1 DMA registers. The backing store is a
32-sector memory disk. Tests compare command status, contents, buffer
selection and media calls, including a final zero-length read. They
also replace the storage context during a USB or media operation and
check which context supplies the next bank and the status packet.
The task invalidates the old command signature before clearing the
rest of the request. READ(10) subtracts the size of the next batch
from the residue. WRITE(10) accounts for the current batch.
All command bytes are exercised, with the three service requests
stopping at a simulated reset.

The PI32v2 tests also step through changes to shared storage records.
They check that the task clears the ready bit before resetting the byte
count, then updates the transfer direction. They check the order of
status and error writes and all three sense bytes. WRITE(10) keeps its
task name published until the status and media error are visible.
An exhausted residue changes the status alone. A bulk timeout, offline
medium or short write also records a media error.

The [bulk status path](usb/status.c) writes a failed command status
before stalling the endpoint, then completes the status in the active
storage context. A zero-length REQUEST SENSE stalls first. Tests switch
the active context during the register write and verify both records.
An offline medium on the first READ(10) leaves the task name published.
WRITE(10) clears it after reporting the failure.

The capacity tests check separate result slots on the task stack.
The media driver supplies a sector count even in the tested error
case. READ CAPACITY sends that word unchanged on error. READ FORMAT
CAPACITIES still converts it to big-endian. A driver that leaves
the result unwritten is outside this test contract.

The [board setup filter](usb/standard.c) shares a short call to the
[power register reader](usb/power.c) during SET_CONFIGURATION. Requests
for EP0 pass through to the generic handler. Once configured, GET_STATUS
returns a zero word for EP1 IN or either direction of EP2. Both endpoint
feature requests stall. [Tests](tests/diff_setup.py) compare the phase,
payload and return value across endpoint numbers and enumeration states,
including setup indices with unrelated bits set.

The primary and secondary interfaces specialize the same
[HID setup dispatcher](usb/hid_setup.h). Both entries match the original
code. Only the primary interface treats a 187-byte report request in
mode 12 as a probe and clears the mode hold. Its calls to the
[report selectors](usb/report_select.c) use short branches.
[Tests](tests/diff_setup.py) cover standard, class and vendor requests
on both interfaces, including overlapping EP0 request and reply storage.
They check which fields are read again after the copy and resolve
registered callbacks by symbol. [SET_REPORT](usb/features.c)
handles motor levels and peer records. Tests supply synthetic data
through the control DMA buffer.

The [EP1 output handler](usb/hid.c) publishes two receive banks. The
first bank takes priority. A short transfer retains the old tail, and
even an empty transfer marks a bank ready. [Endpoint tests](tests/diff_hid.py)
supply OUT data in DMA memory, compare register accesses and capture
the IN packets for the Switch handshake, subcommands and color readback.
They also compare rumble requests in modes 10 and 11. The two unused bytes
in the stored color record depend on the stack and are excluded from the
write comparison.

[System](system/) includes the intrusive task lists and static queue layout.
The RTOS critical section issues a PI32v2 synchronization barrier after
masking interrupts. Tests check cursor movement, duplicate priorities,
the end marker, links in both directions and the fifth queue argument on
the target stack. The scheduler has eight ready lists, two delay lists
for tick rollover and a separate pending list. The [BR23 task slots](system/scheduler_state.c)
keep the running task distinct from the one selected for the next switch.
The [RAM script](reconstruction/ram.ld) checks both addresses and the
sizes of the scheduler and list regions. The tests compare the selected
task, wait and timeout state, preemption flag and software
interrupt request. Scheduler unit tests can acknowledge SWI 0 at the switch
boundary. The [context tests](tests/diff_context.py) deliver the tick and
SWI 0 interrupts through the actual vectors, then run until the CPU returns
to a task. They cover time slicing, a blocking wait with both timeout and
post, and priority inheritance. The LED startup delay is still modelled
separately.

The [kernel](system/context.h) keeps its list, queue, mutex and task
services in one contiguous RAM section. In the factory layout this covers
`0x1254` through `0x2647`. The application core and mass storage worker call
`application_wait`. The Bluetooth, update and input workers call `task_wait`.
Both are short branches to the same [mailbox reader](system/message.c).
The interrupt reader wakes blocked senders as soon as space becomes
available. A queue lock defers the wakeup itself, while a scheduler
suspension moves the awakened task to the pending list until resume.

The task and interrupt queue senders share the same payload copy. At the
ROM copy entry the task sender uses 76 bytes of stack, the IRQ sender 36.
The [queue tests](tests/diff_kernel.py) check both depths. Even nonblocking
task sends retain the timeout state of the general wait loop.

The [idle tests](tests/diff_idle.py) start the scheduler, enter the first
configured task, delete it and check reclamation by the idle thread. The
CPU executes its idle instruction and services the watchdog on wakeup.
The tick suspend and resume callbacks use a 100 Hz clock. The original
resume path multiplies the entire sleep duration by the clock rate with
32-bit wraparound. An indefinite sleep reuses the last cycle adjustment.
The tests check these effects against MMIO writes and all three counters.

The [sleep tests](tests/diff_power_cycle.py) exercise the actual client
list, scheduler, PMU timers, board pins, [USB controller](usb/controller.c)
and flash shutdown together. While the serial flash controller is off,
the trace must stay in internal RAM. A 30-tick request at 32,768 Hz gives
9,830 counter cycles. SI converts this back to 299,987 microseconds and
advances 29 ticks. On early wake it reads the elapsed count instead.
The tests supply oscillator, comparator and counter values. They cannot
establish electrical timing or current consumption.

A scheduled test delays `sys_event` for 30 ticks. The first tick wakes
the idle thread, leaving 29 ticks until the event deadline. At 32 kHz
the sleep callback advances the clock to tick 30, but only the next
tick interrupt wakes the task at tick 31. At 32,768 Hz conversion to
whole cycles leaves the clock at tick 29, and the task runs at tick 30.
The test also releases PA15 during sleep and follows the second sleep
interval. A simulated PMU expiry while flash is off stays pending until
the scheduler resumes.

The [shutdown path](driver/shutdown.c) stops the user task, signals the
RTC pin and enters [soft off](driver/soft_off.c). The preparation step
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
request after 101 power-down writes. Actual cache retention and supply
timing remain unverified.

The [reset entry](system/reset.S) switches from the loader stack to the
interrupt stack and uses PI32v2 REP blocks to clear BSS and copy the RAM
image. The [reset test](tests/diff_reset.py) starts each CPU with dirty RAM,
checks both ends of the cleared area and stops on entry to the kernel.
For the layout link, the RAM image comes from the ELF load segments
at their physical flash addresses. Unrecovered RAM sections remain empty.
The component link has no reset vector.

The reverse handoff to BR23 ROM also runs from RAM. It disables the MMU,
changes the peripheral divider and calls the ROM flash suspend service.
The two stacks, 228-byte workspace, SPI port and boot arguments agree
with the labels in the SDK's `cpu/br23/tools/rom.lst`. The assembly
switches stacks and clears the register file before returning through
RTI. Tests enter this routine directly and stop at the ROM entry. They
check both guards around each area and the 24 MHz oscillator argument.
No ROM code is included in the build.

The [cold boot test](tests/diff_startup.py) continues through page and
stack allocation, the [clock tree](driver/clock_plan.c), hardware debug
bounds and both timer sources. It follows the first RTI into `systimer`
and the context switch to `app_core`. It checks the scheduler and page
tables before comparing exception entry and the P33 reset request. The
exception assembly saves both stack pointers, special registers and the
interrupted register set. The board does not return from this handler.

The BR23 [startup tables](reconstruction/init.ld) run in a different
order from their placement in flash. After the early service, the
[board](system/startup.c) runs three system services and the storage
initializer. [Device startup](system/device.c) visits one charger. The
application samples its online flag and selects LDO15 for either state.
It then visits the general, module and late initializers, in that order.
All three ranges are empty on this board. The loop order follows
`app_task_init` in the SDK's `system.a(init.o)` and the indirect calls in
the 3.6.0.5 image. [Link tests](tests/test_layout.py) check each boundary.

[Board startup](tests/diff_board_start.py) continues on the task stack with
a synthetic SDFILE volume and SPI0 device. At the entry to `app_core` the
test runs the recovered initialization sequence through wake pin setup.
It checks five debug port configurations, including the extra PB1/PB2
write, and the system event task blocking on its first message.

The [SDFILE setup](storage/sd_mount.c) reuses the bootloader flash mapping.
The [directory tests](tests/diff_boot.py) vary the app size and VM record
position. A terminal entry named `vm` still requests a reset. The test
stops on the P33 write and checks that the VM partition is untouched.
All three service pointers and the full startup function now match.
The first case-insensitive match wins when the directory repeats a name.
The [path parser](storage/sd_path.c) counts only invalid CRCs against its
32-entry retry budget. The [write path](storage/sdfile.c) checks every
requested byte against the mapped NOR contents before issuing any write.
The [tests](tests/diff_vfs.py) include a zero-length request and a prefilled
mount descriptor. SDFILE writes just the three letters and terminator of
each volume label. The resource volume starts in zeroed heap storage.

The [application task](system/app_task.c) contains the board setup,
[power](driver/power_setup.c), [ADC trim](driver/adc_start.c) and record
loader after link-time optimization. The 2,058-byte task matches as a
whole. The [stage tests](tests/app_stages.py) enter the same inline
regions in both executables. The board and ADC tests continue directly
from reset through the service tables. Separate settings fixtures start
at the board callback installation or at the record parser with the live
registers from the preceding stage.

Both versions of `app_core` reserve 320 bytes on entry. The application
task in the SDK's `system.a(init.o)` uses a 32-word inbox. The remaining
space holds the configuration parser's 128-byte name buffer and separate
record temporaries. The [configuration test](tests/diff_user_config.py)
checks their offsets at the record reader. A short positive read of the
AEC or LRC record leaves bytes beyond the returned length untouched.
The test varies the previous stack contents to expose these bytes.
It also overwrites the RF power byte after the first store of level 10.
When record 601 is missing the board writes the default and then the
fixed limit. An empty or present record only triggers the fixed limit.

Other frames still differ. The [board test](tests/diff_board_start.py)
verifies each saved stack pointer against its reservation.
It compares every other allocated heap word, the page table outside the
core stack, and the exact set of physical pages and virtual slots in that
stack. Pages lent to another task during a context switch can return in
a different order. Neither stack contents nor saved PCs count as equal.

The [application test](tests/diff_application.py) runs the boot path through
`app_core` to the first `dongle` transition. The core initializes the
[ADC](driver/adc_start.c), loads the [user records](storage/user_config.c),
starts the charger and registers a system event listener. A separate
lifecycle test supplies the results of the dongle transition so that it
can force a failed pause or resume. It checks the active application list,
message completion, and all 256 charge event codes. The application
posts the OTG connection before publishing the input status. For a
keep event it publishes the status first, then posts the disconnection.
The test samples both transitions on entry to the queue and compares
all twenty bytes of each notification, including the unused bytes.

The [startup path](system/app_start.c) also supports requests from other
tasks. A scheduler fixture checks the four words sent from a five-word
buffer. It advances the shared request sequence while the caller sleeps
and verifies that retries and cancellation use the updated value.

The [dongle boot test](tests/diff_dongle.py) continues from reset to the
first gamepad service call on tick eight. It runs the scheduler, record
stores, radio setup, controller mailbox handshake, SPI1 initialization
and [mapping index](profile/mapping.c). The emulator supplies peripheral
responses and raises a tick interrupt when the CPU idles. The test checks
the radio exchange areas, board state, I/O sequence and both directions
of HCI traffic for pairing and reconnect in four modes. It checks relocated
callbacks against their symbols in each build. Switch reconnect and Xbox
pairing are still waiting on delays in the startup sequence at this point.

The [frame test](tests/loop_io.py) then clocks four Main requests into
SPI1 using the live interrupt vectors and task stacks. It follows each
input through ten service iterations and SPI2 LED transfers. The eight
mode and action combinations cover 320 frames. The differential suite runs
another 40 frames after a cold start without oscillator or RF trims. After the first gamepad call, different
stack depths can change the number of MMU page transfers. For each
switch the test checks the frame bounds and the sequence of MMU control
accesses required by that CPU's saved pointers. It compares the resulting
task order and the other peripheral events directly.

This path uses synthetic records. The RF trim lives in VM record 93.
The oscillator offset belongs to the second fixed slot in `btif`, beside
the Bluetooth address. The tests check the calibrated flag as well as the
offset because the default offset is also zero. When both records are
missing, the [measurement model](tests/diff_radio_measure.py) supplies
I/Q readings and sample DMA on the scheduled task's stack. The test checks
the trim checksum and the full record appended to the emulated flash
before comparing host startup and input frames.

The [dongle transition](link/dongle.c) includes the [Main bus startup](link/bus_start.h)
and the two [USB pad](driver/usb_pad.h) configurations. This single
1,476-byte routine matches the original. Its writes set up the SPI port,
chip-select interrupt and command callbacks before the first report.

On an empty VM, several startup reads leave their destination
untouched. The factory code then consumes old stack bytes, including for
peer history and host selection. The [peer history test](tests/diff_profiles.py)
seeds both stacks identically at entry and checks all 383 read lengths.
The routine copies all ten slots even on a zero-length read. The settings
test also observes the stored startup option and rumble profile before SI
overrides both. The last Classic peer, list of four peers and profile
selection share a buffer in [startup](link/dongle.c). A missing mode can
therefore select a host using the first bytes of a previous read. The tests
check truncated records with three stack fill patterns.

The [address writer](storage/address.c) uses 56 bytes of task stack,
including the saved registers. File lookup runs below this frame.
[Storage tests](tests/diff_storage.py) check the depth at file open and
the encoded header at write time. SI later copies saved return addresses
and pointers from this stack as peer data. The [application
linker](reconstruction/application.ld) preserves the corresponding RTC,
VM, interrupt and scheduler entries. On restart, the unwritten buffer for
record 119 also contains the file mode string pointer at byte 22 and a
return address in `sd_open` at byte 34.

On save, [profiles_save](storage/profiles.c) writes the last peer and
selection through one 22-byte buffer. Only its first four bytes change
between the two writes. SI then samples the live mode and alternate flag
to update one of four Classic slots. A callback changing the mode can
therefore select a different slot from the one named in the saved profile.
The profile tests observe both writes and switch the active mode between
them and the slot update.

The [empty-store test](tests/first_boot.py) in `compare-image` erases
both VM banks, the two address slots and the configuration fallback in
simulated flash. SI formats the VM and stores the measured trim in record
93. A fresh CPU then starts with only the NOR contents retained. It reuses
the trim without repeating the measurements. The oscillator offset in
slot 110 remains absent. Only the JEDEC ID read repeats over SPI0 and the
entire simulated NOR stays unchanged on restart.

On each boot, breakpoints capture the caller buffers before and after
the failed reads of records 104, 116, 119 and 120. Both builds must place
the LE and Classic buffers 990 and 598 bytes below the top of the
application task stack. The test compares all 496 bytes verbatim, the
controller copies, the observed RAM and peripheral state, four SPI
transfers to Main and forty input frames on each boot. Without a startup
request the host has not opened by the first input service.

Three additional starts use NOR snapshots taken after SPI0 reports ready
during the first boot. A restart after the VM bank marker or the address
write reaches the same NOR contents as an uninterrupted boot. If only the
header of record 93 was written, SI collects into the spare bank and
measures again. The two banks trade places and all other bytes agree.
These checks stop at the first input service and cover power loss between
completed operations. The model does not simulate interrupted programming
within a NOR command.

The [power button test](tests/power_button.py) continues the complete
restart. Main sends Home in bit 27 of two SPI reports and releases it in
the third. SI maps it to bit 16. The test then drives PA15 low separately
for 18 samples. The last sample requests power-off with a delay of 80.
The two tasks have priority 5. The earlier start request stays first in
the queue of `btmainstack`, then `user_main` takes its tick before
`btmainstack` takes the power-off request and advances the delay to 81.
The test observes the stop signal, the user task posting and consuming
its stop message, the P33 wake settings and the first PMU power-down
write. NOR remains unchanged. The physical connection to PA15 and the
time to lose power have not been measured.

A second path continues the initial boot with the ordinary
[IDENTIFY request](../main/display/board_client.c). The test supplies
[Main's version and model](../main/system/device.c), 7.2.2.8 and
`0x82`, with a synthetic serial. SI replies with 3.6.0.5. It replaces
the default model `0x80` in RAM and programs the four-byte header and
32-byte body of VM record 21 over SPI0. A fresh CPU restores the model.
The serial stays in RAM only. Probing again with the same model issues
no storage request and leaves SPI0 idle.

The [USB startup test](tests/usb_start.py) then raises the two P33
comparators. SI attaches USB and allocates the 688-byte workspace and
endpoint table. A simulated host drives IRQ 9 using the masks set by SI.
It reads the default Switch identity `057e:2009`, configuration and HID
report descriptor. The test follows Main directions to EP1 IN and an
EP2 OUT vibration request back to Main. Both images report a motor level
of 204 on the next SPI exchange and preserve NOR.

If power is removed after the model header has been programmed, the
following startup copies the complete 24-byte trim record into the spare
bank before erasing the original bank. SI keeps the measured trim and
uses its default model until Main sends IDENTIFY again. After that retry
the NOR contents match an uninterrupted sequence with the two VM banks
exchanged. A further restart loads the model from the second bank.

The isolated transition test also checks the separate settings and stick
calibration buffers. The [stage tests](tests/dongle_start.py) stop at
calls inside the 188-byte transition frame. They use the return PC and
registers computed by each image to test profile loading and the SPI
setup independently.

The boot test reaches the first mailbox wait and delay in
[user_main](link/user.c) before dispatching
the host. The [message tests](tests/diff_user_task.py) separately observe
the gamepad, render and random page requests at their call boundaries.
They exercise battery hysteresis, charge debounce, indicator timing,
update pauses and Switch reconnects. During a Switch search the mask
moves between 1 and 8. The test follows a full cycle, including the
transient 16 and 0 before the mask and direction change at either end.
A link notification six, seven or eight PI32 instructions after the
indicator time update can advance the Switch mask instead of taking
the linked or idle path. The tests inject the notification on both sides
of each sample. The [indicator refresh](lighting/indicator.c) runs on
opposite blink edges for low battery and charging. Wake mode still reads
the shared indicator byte. In idle mode SI reads both charge bytes before
testing the blink interval. The later debounce step samples the charger
again. A Switch retry reads the disconnect flag on every countdown tick,
so the radio can arm a new delay before the countdown expires.
The page workspace occupies eight bytes above the inbox. Only its first
six bytes are used.

The [serial update](bluetooth/serial.c) can pause input while USB stays
configured. The user task treats any nonzero pause byte as active, while
[direct USB sends](usb/endpoint.c) check for exactly 1. The USB idle
state is separate. A write request on the LE serial profile resets the
pause counter. Each paused iteration waits one scheduler tick, checks
the flag and waits two more ticks before incrementing the counter.
The [scheduled test](tests/diff_input_loop.py) starts with input paused
and no transfer in progress. After 101 iterations with no new writes
the flag clears. This takes 303 interrupts at 100 Hz. A Main sample arriving
during the last iteration still gets its SPI reply. Its controls appear
in the first XInput reports on the next tick.
A peer update can split the reversed address after its first two bytes.
On a reconnect tick SI samples the disconnect and peer bytes in that
order, even with a disconnect pending. A request arriving during the
100-tick period check takes effect on a later tick. When due, the task
reads the page flag and then the mode. Switching to Flashplay between
those samples blocks the call. Tests count instructions from the
[reconnect timer](link/reconnect.c) update to gamepad dispatch, including
the 600-tick boundary and timer wraparound. The Bluetooth callback is
hooked. The branch after rendering can still delay the next mailbox
post by one instruction.
The [battery tests](tests/diff_battery.py) run each task from its entry
to the motion sampler. A missing ADC reference
makes the BR23 divider return zero. The [scan tests](tests/diff_adc.py)
check the eight-sample history and 16-bit sum for every channel.

[Clock startup](driver/clock_boot.c) reads the eFuse trim and configures
the PLL for 192 MHz. Once scaling is enabled, the [PLL driver](driver/pll.c)
selects the first profile whose system limit covers the request. It uses
the last profile if no row qualifies or scaling is disabled.
Flash modes 3, 5, 7 and 9 lower the serial clock
limit to 50 MHz in all four voltage profiles. The [runtime switch](driver/clock_switch.c)
walks the clock clients before and after changing the dividers.
[Clock tests](tests/diff_clock.py) compare voltage and PLL selection, all
16 flash modes, the bus divider boundaries and both timer clients during
system clock changes. [Flash tests](tests/diff_flash.py) check all 256
serial flash divider values and the order of the cache and bus polls.
The divider routine must stay in RAM across the clock write. Inlining
it into the PLL code would fetch instructions from the disabled flash.
The emulator checks every fetch while SFC is off. Its timer supplies the
completion flag for the three eFuse reads. There is no analog PLL or
crystal model.

The [MMU driver](driver/mmu.c) manages 941 physical pages in two RAM
extents. [Startup](system/kernel.c) rounds the extents inward to leave
the vectors and translation table untouched. The first extent supplies
838 pages and the second supplies 103. The memory tests enter the real
kernel on both CPUs and stop at the first interrupt stack guard fill.
A second entry must preserve an existing mapping without writing the
MMU registers. The tests also check both bitmap levels, each table entry,
the order of MMU writes and transfers between virtual stack ranges.

The BR23 SDK's `vcopy_` in `vmalloc.c.o` moves page tags in a PI32v2
REP block. [Hardware measurements, group 12](https://github.com/jvitkauskas/pi32v2-isa/blob/252f224d3f35598d65120ec32558a6cc2166785e/hw/fm1-2026-11-15-excprobe/README.md)
observed timer interrupts only outside the block. The stack switch
already masks interrupts, but `mmu_move` preserves this boundary even
when called with interrupts enabled. A batch publishes each tag before
clearing its source. Further batches use the remaining count returned
by REP. The report counts the whole routine as assembly. Tests check
the write gate, unaligned addresses, IRQ mask and sizes around 32 pages.
A stepped emulator test requests a timer interrupt between the two
stores and checks that both tags have moved before the handler runs.

The [interrupt port](system/interrupt.c) decrements its nesting counter
in C. The outer unlock couples an unsigned branch with the PI32v2 STI.
When an interrupt is already pending, the timer saves the address of the
following return instruction at `0x0d82`. The empty boot trace finds its
RAM alias `0x02000d82` at offsets 298 through 301 of the `app_core` stack
buffer after a failed read of record 104. The [MMU test](tests/diff_memory.py)
steps through the timer entry and checks the saved PC, flags and caller
stack. The report counts the whole unlock routine as assembly.

The [stack switch](system/stack.c) checks the outgoing stack pointer,
the incoming pointer and then the outgoing guard. A differential test
lets the reset hook return after repairing each pointer and verifies that
the switch uses the repaired values to transfer spare pages. The incoming
task becomes visible before the software interrupt is cleared. The IRQ
has already saved the task registers on the user stack. During the page
transfers the switch holds the return address in a register, then hands
the new task back to the IRQ in `r0`. The [context test](tests/diff_context.py)
checks the interrupt stack pointer when the switch clears the request.
The placed build matches all 164 bytes through `rts`. The compiler emits
an unreachable two-byte loop in the padding at `0x11ee`, so the symbol
remains open.

The allocator's initialization flag and three heap words occupy 16 bytes
immediately after the application registry. The reset copy covers them
before the BSS clear starts at `0x6a00`. The BR23 SDK places these objects
in `.mem_data`. The [kernel state](system/kernel_state.c) keeps them in
one initialized section so a load from flash resets them even on a warm
start. The [layout tests](tests/test_layout.py) require actual load bytes
and verify the word boundary after the byte flag.

The [heap](system/heap.c) uses a page-based variant of `sbrk`. Its two
sentinels map the first and last pages of the virtual arena. A negative
increment returns pages to the pool after [coalescing](system/heap_release.c).
The allocation marker is `0x5a5a0000`. A request with any of its bits set
fails before mapping payload pages, even when the virtual arena has room.
The first such size is 128 KiB. A zero-byte request
still reserves eight bytes in 3.6.0.5. The pinned SDK's `heap_mmu.c.o`
enters an assertion loop on that input, so the SDK build keeps the C
allocator too. [The heap tests](tests/diff_memory.py) also exercise all
six release orders for three neighbouring blocks, with the first split
leaving eight, four or zero bytes before a page boundary. A second trace
checks which pages remain mapped as four blocks merge in stages.

The [reset hooks](system/fault.c) distinguish failures in the MMU, heap,
stack, buffer pool and wake pin controller. The [fault tests](tests/diff_memory.py) check which handler ran
and compare all P33 writes through the first reset request. They enter the
layout and stack guard hooks directly. Other cases exercise page exhaustion,
a duplicate mapping, inconsistent page ownership and stack exhaustion. The
remaining tests invalidate each of the four pool and allocation guards in
turn, then check the first invalid pin of each short GPIO port and unused
wake codes.

The [BR23 diagnostics](system/trace.h) read the PI32v2 return register
even with the log sink disabled. The memory and timer objects in
`system.a` still contain these volatile reads in their LLVM IR. They
also appear on the packet release paths and after a failed event enqueue.
With bit 7 of the wake source set, [the driver](driver/wake_source.c)
samples the interrupt return address and stack pointers before halting.
[The wake tests](tests/diff_wakeup.py) check the last sampled pointer and
the terminal loop in addition to the returning paths. On the pad event
the interrupt reads the first byte of internal RAM. Address zero is RAM
on this target. A volatile byte access with the pinned freestanding
compiler preserves this load. Changing the selector during the P33 read
confirms the handler uses the earlier sample for acknowledgement. The
source of this selector on a physical board remains unknown.

Swapping the two charger callback addresses confirms that the wake logic tests them for
presence and calls the fixed handler for each event. An input wake starts
the input timer even if the stored pointer names the full-charge handler.

[Charger startup](driver/charger_start.c) applies the eFuse trim and
checks the supply over 20 nominal 1 ms intervals. Six positive samples are
enough. Timer 0 reads its clock for every interval. The
[startup tests](tests/diff_charge.py) change that clock halfway through
the sample window and check the ROM lookup order.

[The timer callbacks](driver/charger_detect.c) distinguish a stable
supply, no input and an input below the battery threshold. The latter
keeps the online flag set but reports no input power to Main. The
wake handlers see the full timer handle during cancellation. The timer
service receives the low 16 bits and the callback clears the handle
only when the service returns.

The [running board test](tests/charge_cycle.py) follows a restart and a
Main identification request. Four P33 wakes drive 275 Timer 1 interrupts
between 55 SPI and LED frames. With the board's off filter of 100, the
charger reports input on sample 51, full on 26, low supply on 51 and loss
of supply on 111 of the respective stages. The low supply event initiates
USB disconnect while the charger still reports online. The test compares
the order of events reaching `app_core`, the USB transactions and Main's
input power bit. Comparator levels and interrupt timing are simulated.

[Task stacks](system/stack.c) reserve virtual space in a 480-page arena.
Only the top page is initially backed. A switch retains the live frames
and transfers the unused pages below the outgoing stack pointer. Tests
compare the initial 19-word frame and switches between unequal stacks.
[Interrupt-driven task switches](system/switch.S) need assembly to change
the active stack, save and restore all registers and issue RTI. C handles
page management, task selection and interrupt acknowledgement.

[Scheduler startup](system/scheduler_boot.c) programs the tick timer
again before installing the switch interrupt. The boot stack remains
active until the MMU maps the first task. The port restores its 19-word
frame and uses RTI to enter the task without a C return. The match report
counts the whole mixed C and assembly entry as assembly. Tests verify
the initial register file, both return addresses and status. A successful
RTI never reaches the diagnostic reads of R4–R7, SP, USP, SSP and RETI.
The context test enters this halt path explicitly.
Only `diff` and `match` need the reference in this sequence.

`make -C si layout` links the available code at the recovered addresses.
[The layout](reconstruction/layout.map) lists half-open ranges. When a module
occupies one contiguous span, it keeps the compiler's short calls between
neighbours. The linker plan chooses the base that puts the most symbols at
their known addresses within that span, using only object offsets and the
map. For example, both VM write entry points branch directly to a shared
append routine in the same module. Other functions use separate sections.
A static helper emitted in multiple objects can be named by source path,
as in `.text.bluetooth.packet_pool.list_insert_tail`. The planner selects the
individual object and the checker verifies the local ELF symbol against its
source file.

The first link, `probe.elf`, measures the sizes of these sections after LTO
and merging. For a named constant or initialized variable without a
native input, the probe looks for the same section in the LTO object.
This keeps the layout independent of which source files use LTO.
The second pass reads section ownership and alignment from the
link map and object headers. A body that outgrows its slot can keep its
start if the adjacent space is free. Other inputs go into the smallest
remaining gaps that fit, largest inputs first. The linker resolves each
call and relocation from the original objects. An overlap, missing input
or exhausted space stops the build. The planner reads no reference bytes.
`check` runs against the component link and the final layout.

The [serial flash driver](driver/sfc.c) suspends instruction fetches from
external flash while changing the divider or releasing the port D pins.
Both links keep these routines, P33 transactions and interrupt locks in
internal RAM. The probe collects leftover RAM inputs at `0x5000`. The
second pass places them, including the SPI0 constant pool, in the code
area below `0x28de`. The [flash tests](tests/flash.py) trace
every instruction while SFC is off and reject fetches outside internal RAM.

Both builds use the toolchain's LTO wrapper for the [P33 bus](driver/p33.c),
[interrupt masks](system/interrupt.c), fault handlers, SPI routing and
[SPI transfers](driver/spi_dma.c). The SDK's interprocedural register
allocation option (`-enable-ipra`) lets callers preserve operands across
these short calls without saving extra registers. The `.ram_code.p33`
section keeps the P33 bus in internal RAM when the compiler merges objects.
The interrupt gates use their own RAM entries. Their compiler fences keep
ordinary memory accesses in the masked interval and emit no instructions.
The lock count is an unsigned word. An unmatched unlock wraps it to
`UINT32_MAX` and skips STI. [Kernel tests](tests/diff_kernel.py)
check the enable bit and active priority bits across both wrap boundaries.
A pending timer IRQ during a page transfer under two locks waits until
the outer unlock has published a zero count.
PMU timer reads and writes use the same [bus protocol](driver/p33_bus.h).
The [sleep timer](driver/sleep_timer.c) notifies clients of the planned
duration before the board saves its peripherals. After the regulators
and [peripherals](driver/power_restore.c) are back, the [wake timer](driver/wake_timer.c)
reads the elapsed cycles on early wake. Both paths share the conversion
to microseconds. The scheduler advances by the elapsed time in that case.

The [sleep source](driver/sleep_source.h) programs the oscillator both at
power-on and on a [client sleep request](driver/client_sleep.c). The
BR23 helper `__tcnt_us` in `cpu.a(power_hw.c.o)` rounds a 64-bit product
up to whole cycles and returns a 32-bit interval. The PI32v2 addition
also leaves the high word in the second register. The
[tests](tests/diff_sleep_timer.py) check both the return value used by
the caller and that extra word at the overflow boundary.

The [sleep clock](driver/sleep_clock.c) can receive a zero rate while
changing sources. PI32v2 integer division returns zero on a zero divisor.
Both `div.u.rrr` and `div.s.rrr` have this behavior in the
[PI32v2 hardware measurements](https://github.com/jvitkauskas/pi32v2-isa/blob/252f224d3f35598d65120ec32558a6cc2166785e/isa/pi32v2.toml#L4497-L4541).
The [divider wrappers](system/arithmetic.h) use those operations because C
leaves division by zero undefined. The [contact tests](tests/diff_track.py)
also check that zero-duration drag steps produce no motion on either axis.
The [clock tests](tests/diff_sleep_clock.py)
check all seven stabilization delays and the RC measurement window.
When averaging is disabled after a valid sample, the interrupt writes the
preceding word. The TWS transmit queue pointer occupies that same word.

The BR23 RTOS also uses internal RAM for the IRQ queue send path,
the tick and list operations, and timeout accounting. Each group stays
in a single input section so the assembler can use local branches.
Both links check the RAM location of every member in
[the kernel tests](tests/test_kernel.py).

LTO function sizes first appear in the probe. When two entries contend for
an address, [placement](tools/place.py) reserves the ones that fit their
original spans before trying longer neighbours. This preserves the SPI
pending test used by both the LED and Main interrupts.

The BR23 SDK optimizes clock queries with constant names. The
[clock lookup](driver/clock_lookup.h) uses the same JieLi attribute as
`clk_get` in the [AC63 SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0).
In `cpu/br23/liba/cpu.a`, the LLVM function in `clock.c.o` has the
`always-inline-when-const-args` attribute. The build has no dependency on
that archive. This object also declares `strcmp` as `readonly`. Our
freestanding C headers omit that information, so the ROM declaration in
the clock interface uses the C compiler's `pure` attribute. It can read
memory, including both strings, but does not change the clock registers
or write memory. Even a constant query runs ROM comparisons. The
[clock tests](tests/test_bus.py) check the order and the address of every
name in the [literal pool](reconstruction/literals.h).

The [constant table](reconstruction/catalog.h) starts at 0x1e14570.
Clock lookups use the first three-byte name eight bytes into the table.
ATT packet builders, SPI setup, Switch replies and Timer 1 divisors use
the same base. Two USB handshake packets precede the
[report maps](reconstruction/report_catalog.h) at 0x1e1557c. The USB
descriptor selector uses that second base. The Switch startup code reads
the factory page between the maps using the first base. The last report
descriptor ends at 0x1e158c5. The four Bluetooth inquiry responses start
there, without any alignment gap. The Switch MCU checksum lookup uses
the first base plus 5,973 bytes. The AES S-box follows the checksum table
at 0x1e15dc5. Both the key schedule and the block transform index it from
the first base. The linked table ends at 0x1e15ec5, covering 6,485 bytes
and omitting the trailing C structure padding.
Each module supplies its own constants. The [catalog script](reconstruction/catalog.ld.in)
orders the input sections in both the component and standalone links.
Make substitutes the output directory in native object names. The layout
link places each constant separately and checks its size against the map.
The [layout tests](tests/test_layout.py) verify the address of every member.

The [initialized counters](reconstruction/initial.h) include the Main
version and both tick sources. These C objects have checked field
offsets and initializers. The comparison covers each group as a whole,
including its internal padding. The PIN reply, startup clocks and tick
interrupt use the same definitions in the independent application link.

The compiler also groups constants of equal width. The plan keeps a
constant pool together when every object has a matching size and relative
offset. The comparison checks the linked address, length and bytes of each
symbol independently. This covers the two serial characteristic UUIDs
without splitting the object sections.

`match` checks each placed function and data section against the application.
The address, length and every byte must agree. Function lengths come from
the linked symbol table, excluding any space between bodies. The target fails if an
`exact` entry regresses. `open` marks a known boundary still under study.
`si/out/matches.json` reports code and data separately. The ranges cover
only part of the program. Exclude the separate research results below
when assessing this build.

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

The [flash device](driver/flash.c) derives capacity from the low byte of
the JEDEC ID. Opening the device checks the size of an optional SPI
overlay. The BR23 [linker bounds](reconstruction/spi.ld) coincide at
the clock callback table because this board links SPI code earlier.
The [read path](driver/flash_read.c) removes whitening on direct reads
below the mapped area and uses ordinary loads within the flash window.
The [page writer](driver/flash_program.h) finishes the first page before
advancing in 256-byte steps. The [VM wrapper](storage/vm_flash.c) returns
the requested length even if the device rejects a write past its limit.
The [NOR model](tests/nor.py) tracks every page request, enforces page
boundaries and programs synthetic bytes by clearing bits only.

The [update storage path](storage/update_flash.c) processes 32-byte
directory entries and continues the image CRC across successive chunks.
The SDK header loop consumes one entry per call. Tests cover unaligned
buffers and word offsets on both sides of the 16-bit seed boundary.
The [update tests](tests/diff_update.py) compare erase addresses and sizes,
watchdog strobes and scheduler delays on a synthetic NOR device. They cover
page and sector prefixes, multiple full blocks and a partial last page.
An aligning sector yields if another complete sector remains, including
when the next operation erases a whole block. Aligned blocks and sectors
yield only between operations of the same size. A short final sector is
erased in pages, even when rounding would fill the sector. Tests compare
the operation and delay sequence for both NOR status values 0 and 9.

The BR23 HID configuration in `apps/hid/config/lib_update_config.c`
disables the UPDATE information channel. Its four erase diagnostics
follow the calls in `update.a` member `flash_fs_api.c.o`. They use the same
[conditional logger](system/log.h) as HCI. Both channels are disabled
at link time, so their messages are absent from the image.

The [download task](storage/update_task.c) receives start, write, verify and
commit messages. The [submitter](storage/update.c) starts a [session](storage/update_session.c)
and selects the other slot from the two [directory entries](storage/update_directory.c).
The session captures the request before allocation and checks the caller's
current length again after task launch. Each write posts two unused words
from the sender's stack. The worker takes the bytes from the session buffer.
Tests vary those words and check the resulting write. The sender waits for a
semaphore and the host polls a separate acknowledgement. The original posts the
semaphore twice on an invalid first header. Tests run the worker on a second
stack, check the bytes programmed into the simulated NOR and observe the
two-second reset timer. The timer never fires in this test.

The [cache driver](driver/flash_window.c) scans 128 sets of four tags.
Invalidation includes adjacent lines touching the rounded interval.
The [port tests](tests/flash_port.py) compare tag memory, the controller
registers and the tick delay across a reload. They model the two mask ROM
calls that relinquish and restore the serial flash controller and check
every instruction fetch between them. The emulator treats the CPU trigger
as a no-op. Its effect on hardware remains untested.

The BR23 SPI0 routines share a RAM section because SFC cannot fetch
instructions while it has released the flash pins. The link retains the
same RAM entry points as the BR23 `cpu.a` SPI driver. In the AC63 SDK
2.0.0 `vm.c` object, `load_spi_code2cache` returns immediately and
`sfc_nop_delay` only stores its volatile argument. SI has both hooks.
Chip select also writes the inlined delay value of 10 on each edge.
The [port tests](tests/diff_nor.py) check the stack writes and bus activity.

The [SPI0 path](driver/nor_spi.c) reads the mode from the SFC while
the port is suspended. Its [byte transfers](driver/nor_transfer.c) run in
RAM and send the low 24 bits of the flash offset, most significant byte
first. Dual and quad continuous reads omit the opcode.
Reading the JEDEC ID exits continuous mode and issues a dummy read to
restore it. Register-level tests compare CS, clock widths, byte traffic,
acknowledgements and output for all 16 mode values. The SPI0 lane helpers
use two lines in mode 8 and four in mode 9. The read dispatcher accepts
only modes 0 through 7. Its caller reports the requested size even if a
mode is unsupported or a transfer count has been truncated to 16 bits.

Page programming uses either byte writes or hardware DMA. The SPI0 model
applies writes and erasures at chip deselection and demands a write-enable
command for each page. Tests exercise the status polling delay and all
three erase sizes. The driver rejects an erase if its aligned address
equals the aligned flash limit. That equality test is not a general bounds
check.

The [VM store](storage/vm.c) reads the partition descriptor on every
open. A second open requests a reset without changing the index.
Startup caps the length at 16 KiB and halves it, leaving an odd byte
unused. Only alignment code 1 below 8 KiB selects page erases.
When a copy completed before the old bank was erased, startup writes
the previous active bit as a 32-bit word to the copied bank before
selecting it. Both recovery paths use the same stack word.
The in-memory index contains one 16-bit offset per key. Startup scans
records until the first failed CRC, including the 4095-byte body implied
by an erased header. A dirty tail or more than 80 percent occupancy
triggers [compaction](storage/vm_collect.c). The collector copies live
records to the other bank in key order through a 256-byte stack buffer.
It leaves a pending spare untouched. If a record no longer fits after
indexing, it formats both banks. The [recovery tests](tests/diff_vm.py)
compare the index, bank contents, erase and programming sequence for
different combinations of bank marks and partial transfers.
The [writer](storage/vm_write.c) tests for a duplicate using a read of the
requested size. A shorter, identical prefix can suppress a write. Both
write entry points program the header normally. Only the second uses DMA
for the body. If the header fits and the device rejects the body, the
writer still publishes the new offset. A subsequent [record read](storage/vm_access.c)
checks the entire stored body against the CRC byte, even for a prefix.

The coupled ARM and SI test sends model 130 and requests Switch pairing.
Both records reach synthetic NOR through the SPI1 interrupt, record router,
VM, flash driver and SPI0 registers. No record, page programming or erase
routine is intercepted on this path. The differential test also changes the model, issues
pairing requests for both wireless modes and reads back keys 21 and 121
from fresh instances initialized with only the retained NOR banks.

The [record router](storage/router.c) visits three backends in the
[BR23 registry order](reconstruction/stores.ld). Each entry has six
callbacks, including indexed reads. User keys 1 through 49 and SDK keys
50 through 99 go directly to VM. Keys 512 through 700 use the file.
For other keys the first backend to return exactly one wins. Reads check
that choice again and fall back to the file on a nonpositive result,
even if the first lookup also used that file. Key 102 first checks the six-byte
bootloader address and its big-endian CRC. The [routing tests](tests/diff_storage.py)
replace each backend separately and compare the calls and CRC register
traffic. They assume CRC-16/XMODEM for the peripheral. Higher-level
[record tests](tests/records.py) supply individual record bodies directly.

The [address store](storage/address.c) maps two fixed six-byte slots in
`mnt/sdfile/app/btif`. Each has a four-byte header with an eight-bit check
value, a twelve-bit key and a twelve-bit size. Reads use the slot position
to identify the key. Writes require an erased header. A malformed slot at
startup can trigger erasure of both slots. The tests intercept file and
erase operations on synthetic data and exercise the allocator and mutexes.

The first slot stores the Bluetooth address (102). The second stores the
[oscillator correction](bluetooth/radio_config.c) (110). The latter wraps a
signed 32-bit value in its own little-endian CRC16. The radio checks all
four bytes and uses the low half as a signed correction. Values outside
−200 through 200 become zero, but a valid CRC still sets the calibrated
flag and blocks later adjustments. [Calibration tests](tests/diff_radio.py)
compare the inline restore path, adjustment, record writes and register
tables shared by Classic and LE.

The [PLL tables](bluetooth/radio_pll.c) use a 48 MHz reference.
The compiler evaluates the divider for each 1 MHz channel, including
rounding to 24 fractional bits. Both constant arrays have 83 entries.
The radio consumes 81 triples of control, divider and settling time in
RAM. [Differential tests](tests/diff_radio_pll.py) vary the analog trim
record and bank thresholds and restore all channels after carrier mode.
The [bank scan](bluetooth/radio_scan.c) samples the center, low and high
banks of each group three times apiece. It uses the high bank of the first
group with a lock transition, falling back to bank 15. The sweep reloads
the selected bank at offset 55 before each of its 31 fine steps. A constant
low indication takes both endpoints to tuning code 167. With no indication
the upper endpoint reaches 167 and the lower one stays at 74. Tests check
both paths, the thresholds and the instruction intervals between bank
writes. Physical RF output is untested.

The pinned BR23 library uses a different [radio configuration](bluetooth/radio_config.h).
Its `analog.o` expects the delay scale at offset 10 and bank limits at 22.
SI reads them at 11 and 24. The gain controller also differs. SI sets the
top two divider bits to `10` and writes `0xf0088` before enabling AGC.
The SDK's `btagc.o` clears both bits and writes `0xf0000` instead.
The SI gain program streams 64 rows in descending order. Each pair of
word writes takes adjacent PI32 instructions and starts seven instructions
after the preceding pair. These intervals describe the emulator trace,
without inferring the RF hardware's clock timing.

[Radio startup](bluetooth/radio_start.c) reads oscillator record 110 and
the twenty-byte I/Q trim record 93. With a valid CRC, the test follows
startup from the first clock selection to the status pins. It checks
all 128 data writes to the [gain controller](bluetooth/agc.c) in reverse
entry order, the analog power limits and the selected PLL bank. A short
read or a bad CRC starts a fresh measurement. The [transmit DC sweep](bluetooth/radio_tx_dc.c)
tests 200 offsets on Q, then I, and repeats both passes from the first
pair of winning offsets. [Transmit I/Q](bluetooth/radio_tx_iq.c) then
scans 60 amplitudes and 60 phase corrections. It divides the larger
amplitude by the smaller one before scaling the ratio by ten.

For [receive DC](bluetooth/radio_dc.c), the ADC discards ten captures.
The controller filters 63 of each 64 DMA words in reverse order and
adjusts each channel until convergence or the 2,002-attempt limit.
[Receive I/Q](bluetooth/radio_rx_iq.c) rereads the final sample after
ten conversions at each amplitude. The phase sweep uses the signed
mean of ten samples, with the sum wrapping to 32 bits.

[Cold-start tests](tests/diff_radio_measure.py) provide synthetic data,
exercise the timeout and compare the DMA destination, trim record and
CRC. They check the PI32 instruction counts between conversions inside
each sweep and between ADC captures. The transition from transmit
amplitude to phase still takes one more instruction than the original.
The full startup routine remains open in the byte comparison.

The [file configuration reader](storage/config.c) checks a list starting
at offset 512 of `btif` before using the defaults in `cfg_tool.bin`. Its
first record determines whether the list is enabled. A failed lookup,
including a later checksum error, falls back to the defaults. Key 101 has
twenty Bluetooth names, each with an enable byte and a 32-byte payload.
As in the application, the reader assumes a well-formed mapped region and
does not validate every span against the file size.

The [packet allocator](system/buffer.c) stores a pool header and the
free list in the supplied memory. It scans forward from the last allocation
and keeps the best fit on wrap. Reading a queued packet clears its channel
bit. Only the last release unlinks it and coalesces the adjacent free blocks.
The [differential test](tests/diff_buffer.py) compares all pool memory,
including the headers and bytes left over from previous allocations.

### Host and controller boundary

The [host command encoder](bluetooth/hci.c) uses 40 [HCI command
descriptors](bluetooth/commands.c). Tests compare packets at the transport
callback for every descriptor. The fixed descriptor table must set a count
with `L` or `Y` before `V`, `X` or `Z`. An `X` field consumes words and leaves
the converted byte count for the next field. The [transport tests](tests/diff_hci.py)
check this sequence and an event with all 255 parameter bytes.
They also cover the create and disconnect
paths with all 256 mode byte values. Create Connection reverses the six
address bytes. Mode 15 uses packet types `cc18`, scan repetition 1 and
clock offset `e433`. Mode 19 uses `3318`. All other modes use `3306`.
The ARM test sends a pairing request while a connection is pending and
checks the HCI Disconnect command before the nonvolatile write and reset.

The [Bluetooth main task](link/bluetooth.c) consumes the one-shot mode
record, schedules pairing or reconnection, and switches between cable,
Classic and Flashplay operation. [Mailbox tests](tests/diff_bt_main.py)
compare delays, records, outgoing HCI commands and input reports. They
verify the 80-byte task frame with the mailbox at offset 16, the reversed
page address at 50 and the wake record at 56. The latter leaves byte 4
and bytes 6 to 23 untouched.

Startup publishes the saved mode and action, clears the record, then
samples both fields again after the storage callback. Each action has
its own mode switch. Pairing preserves the mode delay. Both resume and
explicit reconnect clear it, but only the latter sets the connect request.
The tests replace both fields during the write and check all three actions.

Reconnection samples the mode after the ROM copies the saved peer but
before clearing control readiness. Pairing samples it after the clear.
When HID is down the task consumes the entire disconnect byte. Only its
low bit triggers an outgoing request and stops both motors. Switch simple
reports write the report ID first and then sample the other eleven bytes
individually. The tests change each following byte while the previous
one is in the packet, on both Bluetooth and USB paths.

During Flashplay shutdown, the task publishes wake mode before setting
the wake delay. Disconnect carries the low 16 bits of the
stack pointer. Passing the two-byte LE handle as a structure reproduces
this behavior. The PI32v2 ABI puts a copy at the start of the outgoing
argument area and passes its address. The HCI encoder reads this native
argument slot as a word, so the tests compare the entire packet and
the handle copy. A typed integer access through `va_arg` would not be
valid for both a promoted Classic handle and an aggregate argument.
`hci_word` uses the compiler's fixed-size copy intrinsic to read the
object representation of the aligned slot in the freestanding build.

The [host task](bluetooth/host.c) shares its H4 event queue with the
controller. When the host starts, the task looks up the current owner
again after allocating the arena, clearing it and creating its buffer
pool. The [host tests](tests/diff_host.py) transfer ownership at each
boundary. During a failed Classic connection the host publishes the retry
action before the delay. When saving a Flashplay profile it publishes the
signature before the flags. The tests sample the intermediate state of
both pairs. They also compare the order of the wired request and wireless
selection changes. A remote user disconnect can request USB before the
selection clears. Timeout processing clears the selection first. An LMP
timeout also clears the pending disconnect. Toggling the retry flag as
soon as USB is requested confirms a final flag read before advertising
resumes. The host can still withdraw the wired request at this point.

The host mailbox fits eight words before the address scratch space.
The [H4 transport](bluetooth/transport.c) copies events into the host
pool and posts the original ACL packet pointer with a separate length
word. Only the low 16 bits of the input length reach the queue. The
inbox test changes both sources before the task runs. The copied event
keeps the original interval, while Classic and LE dispatch see the new
channel IDs. Each dequeue preserves the unused words of the inbox.

When an LE connection opens, the task takes a separate six-byte address
snapshot for each of the ten saved peers. The tests change each octet
between two history entries. When sending the four SMP replies the host
reuses one short H4 buffer and reads both handle bytes for each packet.
The tests change the handle after each transfer.

The [startup sequence](bluetooth/host_init.c) normally sends
one command and waits for an event. Advertising parameters and data go out
together. The host calls the BR23 ROM copy routine even when the scan
response is already in place, then samples its length again for HCI.
[Startup tests](tests/diff_host_init.py) change this length during the
transfer and observe the host state when the incoming link is announced.
The 1,106-byte sequencer reloads the active host after the transport call.
The tests replace it during Read Local Version and check which instance
receives the waiting step. On the initial Switch page a peer change during
the first two address writes affects only the following four bytes.

Startup and [LE disconnect recovery](bluetooth/host_resume.c) share
[advertising commands](bluetooth/host_advertising.h). The tests observe
the six-byte undirected address 32 bytes below the entry stack pointer
during startup and 38 bytes below it during recovery. The initial Classic
page uses a separate six-byte address 26 bytes below the entry pointer.
Disconnect recovery sends the four commands without waiting for replies.
It advances the live step byte after each transport callback. A fifth step
only records completion. Tests replace the byte during each command and
check the resulting payloads, including a wrap from 255 to zero.
A [restart](bluetooth/host_start.c) reuses the existing pool.
The [host tests](tests/diff_host.py)
inject events through the real transport and observe commands, delays and
outbound ACL packets. They also cover the Switch report interval in sniff
mode, Classic HID channel setup and LE key distribution. On receipt,
the [ACL dispatcher](bluetooth/host_acl.c) routes by the low handle byte.
The host task uses the full twelve-bit handle to choose the packet pool
on release. Tests deliver
both transports to the running host task and observe the release calls.
The task reads the low byte first, then the high byte. A test substitutes
a different packet before dispatch. The dispatcher reads the low byte
again, while the task returns the buffer to its original pool.

The legacy PIN reply declares four significant digits. The command
encoder copies a 16-byte field. In this build the remaining twelve bytes
contain the two clock names `uart` and `plnk`, their terminators and the
first two entries of the port D wake pin list. The [shared literal
layout](reconstruction/literals.h) keeps that read within a single object.
The clock and wake drivers use the same fields. The host test compares the
complete wire reply, including the otherwise unused bytes.

The Classic and LE paths write the low channel byte before reading the
high byte. LE reuses the handle byte that selected the path, stores both
bytes including the flags and then masks the handle to twelve bits.
The request record receives the original channel even if the current
channel has changed. [Header tests](tests/diff_host.py) change the packet
and the shared fields between individual stores.

The LE host reads the attribute type before publishing the request channel.
For Find By Type Value it reads the service UUID later. For a connection
parameter update it uses the original connection handle and identifier
but reads the opcode after publishing the channel. Tests change each
field at this boundary and compare the reply and the saved identifier.

The original inbound ACL routine spans 9,630 bytes including jump tables.
The [dispatcher](bluetooth/host_acl.c) and the Classic, LE, GATT, serial
and Flashplay handlers use link-time optimization. The transport supplies
a separate HCI sender for outgoing ACL packets. Channel configuration and
Flashplay status replies retain their own call frames. The region report
maps the inbound range to the common entry. Both versions save 52 bytes
of registers and reserve 872 bytes for locals. Machine code and
private temporaries still differ.

The dispatcher owns the [reply buffers](bluetooth/acl_reply.h)
for a single ACL dispatch. Immediate SDP search responses, Classic signaling
and three ATT declaration lists share one slot. LE parameter updates and
all three pairing responses use the primary ATT area. The channel
configuration request has a separate frame. Tests compare transport
pointers and check that Classic and LE assign CIDs 1 and 5 respectively.

The [ACL tests](tests/diff_le_acl.py) prefill the 382-byte history
record at offset 78 from the local stack pointer in both builds.
Short reads replace only the supplied prefix before the in-place update.
The [GATT tests](tests/diff_gatt.py) check the Main serial buffer at 60,
the Classic buffer at 460, the Flashplay command and selector at 560
and 580, and the 255-byte ATT value at 617. The two Flashplay status IDs
occupy offsets 584 and 588. Version and profile reads reuse a 20-byte
wire buffer at 593, followed by the acknowledgement at 613. GATT tests
seed all 33 bytes from the first ID to the end of the acknowledgement
and compare even the bytes left untouched by a short reply.

In both links the seven-byte SMP feature or Main revision slot starts at
offset 3. The 50-byte primary H4 reply starts at 10. The three largest
ATT declaration lists use a 53-byte view that overlaps the first three
bytes of the inactive serial or confirmation slot at 60. Tests check
those last three octets and the untouched 13-byte tail.

The reconstructed decoder stages a three-byte ATT write header at the
start of the frame. The factory keeps these fields in registers. The
write tests start with different bytes there and alternate requests,
commands, reads and full declaration lists on the same stack. They
compare the outgoing packets and every byte of the reply workspace.
The [host task test](tests/diff_host.py) repeats the comparison through
the mailbox, including the gap before the history record at 78.

[Classic signaling](bluetooth/signaling.c) handles incoming and outgoing
SDP and HID channels. [Connection requests](bluetooth/channels.c) stage
a 17-byte H4 template in a 100-byte buffer, as in channel configuration.
The host writes a new identifier, copies the template including its
identifier of 2, then restores the new value. [Tests](tests/diff_channels.py)
observe all three writes and check the 16-byte ACL span and the unused
83 bytes on the stack when the host sends the request. Changing the
channel ID, identifier and handle just after the copy shows that only the
handle is sampled again. A second change when the identifier is restored
leaves the outgoing handle unchanged.

When configuring RFCOMM the host reads the two bytes at offset six of the
constant table, between the HCI format strings
and the device names. They are zero in the image. Changing only this pair
in the emulator changes the outgoing channel ID in both builds.
[Tests](tests/diff_signaling.py) compare the
signaling branch directly with the factory ACL entry on CID 1. They
follow the control and interrupt channels through configuration and check
that a peer disconnect requests the correct link or cable transition.
A Configuration Request selects the peer CID by matching HID control
first, then interrupt. An unbound CID falls back to SDP even when
RFCOMM was selected for the preceding connection. This explains the
unvisited RFCOMM case in the factory configuration response.
An incoming HID interrupt request reads its source channel after the scan
command returns. A disconnect response echoes the incoming channel, then
uses the current source channel to decide whether HID setup should start.
The tests replace both values in the transport callback. They also change
the shared fields after each channel argument is published. Configuration,
disconnect and information replies keep the original handle and request
ID. A successful connection response installs the destination from the
packet even if the shared argument has changed.

The [Classic ACL dispatcher](bluetooth/classic_acl.c) routes by local
CID. [Tests](tests/diff_classic_acl.py) submit complete ACL frames, check
SDP transactions and compare both HID channels. The dispatcher retains
the request ID and the two argument bytes while publishing the header.
In mode 19 the next Main exchange returns the Xbox rumble percentages
scaled to 0–255. The left level comes from the saved header. The right
level and both timeout decisions use later reads of the packet.
In mode 18 the rumble report and MCU request are copied one byte at
a time. Only the MCU mailbox includes the ACL header. The tests change
the input between successive reads to check these boundaries.

Immediate SDP search replies use the connection handle from ACL routing
and the two transaction bytes received on this request. The destination
channel is read when building the reply. The tests replace each field
after both transaction bytes have been published.

The Classic [service database](bluetooth/services.c) describes the HID
and PnP records in modes 18 and 19. The [SDP tests](tests/diff_sdp.py)
reassemble 64-byte fragments, parse the data elements and verify both
report maps, channel numbers and device IDs. The host selects fixed HID
and PnP extents even when the length encoded in a service record changes.
Stepped tests change the phase and continuation word during header output
and replace the source pointer and offset during a fragment copy. The
current fragment keeps the values it already read. Nine queries complete.
For a Switch search restricted to the HID service, the original did
not return from the final one-byte fragment in the emulator. Only the
preceding six fragments are compared for that query. The [response
builder](bluetooth/sdp.c) preserves the original length arithmetic.

The database and builder use link-time optimization. Continued fragments
sample the record pointer and the 16-bit continuation offset after the
header call, then index bytes within that snapshot. The two SDP routines
share a 658-byte code section for short calls to the header writer. The
1,234-byte service database has a separate layout check.

[GATT discovery](bluetooth/gatt.c) selects [prebuilt responses](bluetooth/gatt_database.c)
by profile and handle range. The serial profile advertises MTU 133. HID uses MTU 23.
Find Information and most characteristic lists reuse the same H4 reply
area. The revision and input/output lists at handles 12–16, 17–33 and
23–33 use a second buffer. The largest primary replies need 53 bytes.
Fixed attribute reads reuse the primary buffer. The device name and the
first report map fragment go into a 255-byte value buffer immediately
below the saved registers. Tests check all three factory stack locations
and require the source build to reuse distinct buffers without prescribing
its private frame offsets.
[Discovery tests](tests/diff_gatt.py) exercise every nonempty subrange
of handles 1 through 53 and the open end 65535 for Find Information and
characteristic discovery. The tests compare returned packets, silence,
request identifiers, delays and the request for LE connection parameters.

The [ACL send API](bluetooth/hci.h) takes a 16-bit byte count. Both
Find Information responses pass their selected length through this
interface. The [Read Blob response](bluetooth/att.c) takes an 8-bit
payload length. [Tests](tests/diff_att.py) cover 0 through 244 bytes,
leaving space for the headers and the extra byte copied by the host.

The [attribute reader](bluetooth/attributes.c) exposes Main's BCD version
as the GATT Firmware Revision string. The host updates the seven characters
in RAM, reads the length from the writable ACL header and copies the full
17-byte H4 template. It then samples the live connection and channel.
The ARM interoperation test sends
`0x7228` via the SPI client and reads `7.2.2.8` from an emulated LE peer.
The touch report map contains three contacts and an eight-bit count.
Tests reassemble its 196 bytes and check every Read Blob offset from 0
through 196, including the final update to the control state. The handle
is captured from the packet. The offset is read from the shared request
after publishing the report-read flag. One extra octet is copied but not
sent. On the final fragment this is the first Usage Page byte of the
adjacent Switch descriptor in the [report catalog](reconstruction/report_catalog.h).

[Flashplay commands](profile/command.c) return the Main serial number and
SI revision, select the reporting mode, drive the motors and transfer a
profile in 16-byte blocks. The upload order adds a third axis, five motions
and twenty buttons after the macro steps. Reads follow native slot order.
Mode changes and status requests share a [20-byte status reply](profile/status.c).
The version and profile reads reuse one 20-byte reply slot, separate from
the request. The dispatcher publishes an eight-bit length and copies that
many bytes into the mailbox. It then stages commands of up to 20 bytes,
including the empty write. The remainder of the local command is untouched.
The [Main exchange test](tests/interop.py) checks both identity notifications
against the serial number and version exchanged over SPI.
The [write tests](tests/diff_gatt.py) check all 64 blocks in both directions,
feedback, checksums, subscriptions and the subsequent parameter request.
Both serial Write Requests and Flashplay Write Commands copy the incoming
value one byte at a time. Tests replace the next byte at each boundary of
a 20-byte write and trace an updated motor request through to the Main
feedback fields. The frame loop consumes the length before resuming input
reports.

The [serial profile](bluetooth/serial.c) carries product information,
rumble settings and image downloads. [Serial tests](tests/diff_serial.py)
compare partial and full fragment groups, rejected sums and timeouts.
A synthetic 731-byte image travels through ATT writes, the task mailbox
model, the actual update worker and the simulated NOR. Tests capture the
notification payloads before HCI allocation. No device is involved.

The [ATT replies](bluetooth/att.c) carry the active handle and CID.
[Packet tests](tests/diff_att.py) check every transmitted byte, including
MTU exchange, discovery, errors and long reads. The two-byte read helper
returns the high input octet followed by zero for both real callers
and for synthetic values. The LE parameter request bypasses the host
transport and uses a separate signaling identifier.

Flashplay sends [direct input and touch reports](profile/report.c) on
separate [ATT characteristics](bluetooth/notification.c). Both share
five outstanding credits. The touch path skips its first 30 attempts.
Both paths stage the full value before building the packet. The second
copy clears the high byte of the length. For example, the factory code
stages 257 bytes but copies just one of them to the packet. The ACL and
L2CAP lengths wrap separately after adding seven and three respectively.
The direct input path checks the subscription after reserving two
512-byte buffers. With the interrupt channel enabled and no subscription,
only the first buffer is freed. [Tests](tests/diff_flashplay.py) also run
the real PI32v2 heap. In that state both builds retain 520 bytes including
overhead for each of the first five attempts, then stop at the credit
limit. This measurement uses synthetic state and does not establish how
often that combination occurs on hardware.

A [mapping](profile/mapping.h) holds three axis bindings, fifteen motion
bindings, sixty button bindings and sixty sequence steps. At most six
[contacts](profile/track.c) can move at once. A release occupies its slot
until the report producer acknowledges it. [Contact setup](profile/start.c)
positions the track before sampling the two signed jitter bytes. It reads
the scale and curve fields after the callback returns. [Analog movement](profile/follow.c)
uses separate ramps for continuous movement and triggered movement.
A [stick sequence step](profile/sequence.c) samples the coordinates and
magnitude before marking the track engaged. Any nonzero engagement byte
survives the step, including values inherited from the activation word.
[Tests](tests/diff_controls.py) change the magnitude at first engagement
and verify the coordinates for all six normal and reversed stick steps.
The [tick handler](profile/tick.c) selects the sequence before checking
for cancellation. If a binding changes during that check, the current
tick retains the original sequence type and uses the new source. A fresh
release activates its slot, resets the age and then records tick one.
The tests watch this transition on each of the six slots and compare the
order of controller and profile accesses throughout the tick.
`make -C si diff-axis` compares [normalization](profile/axis.c) for all
65,536 signed stick pairs on one axis binding. This checks both the raw
and filtered coordinates. At a radius of 115, the second pass uses the
intermediate level of 128 even though the stored magnitude is 127.

The [controls stage](profile/controls.c) takes the button snapshot before
incrementing the touch report phase, then samples both sticks before
normalizing either. Changing the input at each boundary tests which frame
supplies the mask and the right stick, including phase wraparound.
The [direction classifier](profile/response.c) returns one of four
directions. Its caller uses the low byte and clears the previous mask
for any other value. Only the component tests inject out-of-range return
values at this call. These two default branches account for eight bytes
of instructions that the standalone suite cannot reach through the real
classifier.

The [profile tests](tests/gamepad_profiles.py) load and index complete
bindings, then pass Main samples through the gamepad service. They check
both release orders of a chord, stick takeover, all eight sequence steps,
and the lifetimes of taps and held contacts. A centered hold resets its
counter when the contact activates. Releasing it after twelve samples
ends the contact immediately. After thirteen samples it survives release.
A replacement waits two ticks. A pan stops when a stick binding takes
over and resumes after the right stick returns to neutral. When switching
to direct input, the release report holds three contacts. The remaining
releases follow in a second frame. With no more contacts to send, the
idle count advances. A frame starting at 601 clears all pending credits.

Two tests inject a change to shared state during a frame. Replacing a
left follow binding before contact allocation makes the new contact
use easing. Publishing a synthetic third stick at the direction call
checks the held, ordinary and toggle motion paths. Normal Main samples
have two sticks. These probes leave the called functions intact.

During chord detection the gamepad service reads the first hold counter
before the active flag. Profile indexing can clear both tables.
Starting a new two-button chord can invoke the contact jitter callback.
The host retains the two original keep flags. When neither is set it
checks the updated hold counts against the three-frame chord window.

An exclusive left track arms a seven-frame hold and consumes its first
tick immediately. The left stick then stays blocked for six more frames.
The right stick clears its follow timers without this delay. Tests trace
the intermediate count and both timer resets, then release the blocker.

[Motion processing](profile/motion.c) samples both gyro axes before
publishing either. Held and bound movement use this sample even when
the published readings change. The response curve takes a local copy of
the stick coordinates. Its caller samples the profile gains after the
curve returns. A latched toggle bypasses the button lookup. An ordinary
binding samples its type after that lookup. A held track starts a
two-tick countdown. If its source is no longer active, SI consumes
one tick immediately. Otherwise it reads the current count after the
movement calculation.

Stick and binding actions publish the movement before
inspecting the contact cooldown and setting the timer. Direct contacts
keep their type across the source check and use the current delay.
An idle frame also publishes the zero delta before decrementing the timer.

The [Flashplay frame](profile/frame.c) reads the uncalibrated Main axes
and forwards the selected feedback levels to the SPI reply. During
[output](profile/output.c) a contact packet carries three five-byte
records and a count. The builder overwrites only the selected slots.
[Tests](tests/diff_controls.py) compare all 17 workspace bytes when the
initial contents are identical. Across whole frames they compare the
count and populated records because unused bytes depend on stack history.
A direct report always has 20 defined bytes.

The [LE host](bluetooth/smp.c) uses [software AES-128](bluetooth/aes128.c)
for legacy pairing and private address resolution. This is separate from
the radio's AES and CCM peripherals. Tests use the FIPS 197 block example,
the Bluetooth Core `c1` and `ah` examples, and synthetic peer records.
The single-block [driver](driver/crypto.c) and [CCM driver](driver/ccm.c)
move four words per block with the BR23 port at `0x1e4300`. Both use
`-O2` and the same LTO link as the interrupt routines. The CCM entry
retains both transfer directions and the full header interface, even
though both LE callers supply a one-byte header. The [port tests](tests/diff_ccm.py)
check the order and values of accesses to the peripheral registers.

The six software AES functions occupy one 702-byte unit with local calls.
[Transfer tests](tests/diff_aes128.py) check the 16-byte input copy, the
ten ShiftRows and nine MixColumns copies, the output copy and the final
clear. They check the same sequence with separate and in-place buffers.
The [SMP block routines](bluetooth/smp_block.c) share the byte-order
conversion used by both operations. The tests cover every byte alignment,
in-place reversal and an XOR destination shared with either input.
[LE ACL tests](tests/diff_le_acl.py) compare signaling and SMP traffic,
including the update and reload of the ten-slot peer record. The incoming
address is compared against the first slot even when the saved index
points elsewhere. The test supplies both matching and distinct addresses.

The controller's [packet formatter](bluetooth/format.c) packs little-endian
integers, connection handles, addresses and byte strings. Both profiles
reproduce the 224-byte size routine and 346-byte encoder from C. The
functions correspond to BR23 `__vsprintf_len` and `__vsprintf`, which use
a binary descriptor language. A `bNN` list resets the size accumulator,
even when the encoder has already written fields.

All controller descriptors are firmware constants. A block (`B`) requires
a length from `L` or `l`. The latter also emits the low length byte.
The CSR Harmony reply uses `LB` to echo its payload. The host command
encoder in [hci.c](bluetooth/hci.c) has a separate format in which `B`
denotes a Bluetooth address. [Formatter tests](tests/diff_bluetooth.py)
check length and payload separately, including intervening fields.

The [controller packet pool](bluetooth/packet_pool.c) has two circular
lists. Packets remain in the queue after a consumer claims them. A second
push makes a packet available again at its original position. Releasing
it unlinks the packet, returns its extent to a sorted free list and joins
adjacent extents. Differential tests compare the entire pool at all four
starting alignments, including the guards and the free block headers.

The allocator, deallocator and DMA wrappers form one short-call group.
BR23 `lbuf.o` confirms the list operations. The SI variant adds guard
words on both sides of each header, making a free header 20 bytes and a
live header 24 bytes. Detaching a block leaves its own links intact so a
coalescing walk can continue from the removed block. As in BR23
`hw_dma.o`, only the selected direction needs an initialized pool. The
[DMA queue tests](tests/diff_le.py) check both missing-pool assertions
and successful allocation in the opposite direction.

The [controller mailbox](bluetooth/controller_mail.c) stages a link event
48 bytes below the caller's stack pointer. The link and three arguments
precede a copy of the PI32v2 argument cursor. A fourth argument reuses that
slot once the cursor has been closed. [Mailbox tests](tests/diff_hci.py)
prefill all five words and verify the payload and unused slots. They also
block a sender on the full 512-byte mailbox, compare both complete task
control blocks and follow all three attempts to post the same message.
Each failed attempt delays the sender by two ticks. Interrupts and the
controller itself return immediately when a link event cannot be queued.

[Controller startup](tests/diff_classic_start.py) runs from transport
initialization through the first mailbox wait. It compares the HCI and LE
workers, Classic and LE packet pools, voice bank offsets, timer reset and
power registration. It also delivers IRQ 28 using the installed vector.
The [receive tests](tests/diff_classic_irq.py) deliver IRQ 27 separately.
A second startup test enters the [controller task](bluetooth/controller_task.c)
before radio calibration, then [delivers queued messages](tests/diff_controller_task.py)
to acknowledge startup, run both workers and start and stop LE advertising.
The two update requests reach the same empty board callback. The test
also sends a scan command and opens an incoming Classic link through the
mailbox. The [radio event handler](bluetooth/lmp_event.c) assigns handles
starting at 48. Each open publishes the selected handler before writing
the stage and step together at offset 40. This happens after any delay
to limit an existing peer. A name query uses a separate handler from the
two regular roles. [Event tests](tests/diff_lmp_event.py) cover slot limits,
role changes, power requests and the order of synchronous link events.
Classic and LE report completed packets using the same `1H2` descriptor.
The middle field is a connection handle. The tests check the descriptor
at the HCI call as well as the packet, since `122` encodes identical bytes.
For voice modes 0 and 1 the controller asserts after programming the DMA
banks. The tests compare both machines at entry to the assertion handler.

### Classic discovery and link control

[Baseband commands](bluetooth/classic_device.c) maintain the local name,
scan parameters, event masks, class of device and response data.
The [scan policy](bluetooth/lmp_scan.c) cancels the retry timer before
asking the radio to [release its scan](bluetooth/scan_stop.c). Internal
radio transitions use the same release code without cancelling the retry.
Both timer cancellation entries [wait for a pending post](system/timer_cancel.c)
and remove the callback from the current task's queue. The timer task
reclaims the record on its next pass.
[Reset](tests/diff_discovery.py) cancels a pending page, both scans and
the supervision timer. The controller sends the cancellation event before
Command Complete. The [scheduler](bluetooth/activity.c) shares three frames
between discovery and established links. The [idle activity](bluetooth/radio_idle.c)
uses a separate deadline when an upcoming radio event limits sleep.

[Inquiry](bluetooth/inquiry.c) uses 1.28 second units at the HCI boundary.
The [result tests](tests/diff_inquiry.py) check the short and extended
forms separately. In the short form an extra zero before the class of
device shifts the subsequent arguments. The low clock-offset byte reaches
the RSSI field. The extended event reports the signed RSSI and the 48 bytes
of response data in their expected positions. The duplicate filter compares
30 CRCs but increments the index before writing a new signature. The 30th
write overlaps the count and limit. The test checks both resulting bytes.

[IRQ 27](bluetooth/classic_rx.c) checks each allocated frame once per
receive clock. [Discovery](bluetooth/discovery_irq.c) decodes the 18-byte
FHS packet, adjusts the piconet clock and passes the frame to the new link.
The tests follow paging in both roles, clock wrap, alarms, extended results,
[role switches](bluetooth/role_rx.c), control traffic, fragmented ACL packets
and [test-mode loopback](bluetooth/radio_test_rx.c) on both DMA banks.
With `SI_RAM_ORDER=1`, they compare individual accesses to discovery
owners, DMA descriptors, link records and both ACL pools. The inquiry
result callback can replace its owner. Its remaining count and deadline
use the same request after the callback. Role rollback retains the scan
selected before sampling the DMA toggles.

A role scan can see a new receive clock before either bank is ready.
The scanner retains its previous bank number, initially `0xff`. At
`0x1e249e8` the original reads the status halfword at frame offset
`40 + 2*255`. If the status is bad, the controller clears the high
ready bit and sets bit 14 at `32 + 2*255`. Both halfwords are in the
Classic exchange RX pool for every frame. The test drains a rejected
packet, then advances just the receive clock. It checks the accesses
on all three frames with either toggle and leaves the RX pool intact
before the interrupt.

A test control packet marks the opposite TX bank empty on the frame
that supplied the toggle, then submits to the selected bank on the
current frame. The tests cover either bank with the other still busy
and a frame handoff between those operations. Test mode polls the
transmit pattern after retiring each packet. On `TEST_OFF`, the
context has already been cleared and the BR23 reads
the `started` byte at physical address 10. This is RAM below the first
routine at `0x40`. The SDK's `bredr_dut.o` uses `allow-nullptr-deref`
for this handler. The corresponding `-fallow-pointer-null` applies to the
[test receiver](bluetooth/radio_test_rx.c) and its
[TX service](bluetooth/radio_test_tx.c). With `SI_RAM_ORDER=1`, the test
checks both TX status reads. If the second RX bank also has a sync-only
packet ready, the same interrupt checks `started` once on RX and twice
more on TX. The test checks all five reads in either bank order.

The vendor search timeout clears its global request pointer before computing
the address for event `0xef`. The resulting six bytes at `0x5c` come from the
first few instructions of `p33_and` in RAM. Both links put the
[PMU bus](driver/p33.c) at the start of RAM code so this packet remains
the same after linking. The IRQ test compares the whole event, including
the address copied from RAM. Changing the code at this location can
change the packet.

[Vendor paging](bluetooth/random_page.c) samples the phase bit after
`radio_open_link` returns at `0x1e2578e`. Opening a link can release the
search request. Its only allocator, `bt_malloc`, reserves space in the
static ACL TX pool. The receiver saves the byte offset in that pool
while the request is live. The IRQ tests check both the ordinary handoff
and immediate reuse by the firmware allocator during link notification.
Reusing the slot clears the sampled phase without changing the clock
offset already programmed in the frame.

[Link control](bluetooth/link_control.c) distinguishes an existing link
from a peer that needs paging for a name request. Inquiry and Write Class
of Device use the same [24-bit reader](bluetooth/bytes.c) at offset zero.
The linker promotes its three byte loads to scalar arguments. The tests
enter through the HCI queue and through the controller task interface. They also check
the role callback arguments, the fixed first page returned for extended
features and the two clock-offset paths. Both feature queries resolve the
handle again after Command Status. A transport callback in the test moves
the handle to the other link. Cancelling inquiry through HCI uses the
command event buffer. Internal cancellation uses the Classic event buffer
for the same three wire bytes.

Link control writes only the opcode for commands `0x042d` through
`0x042f` and `0x0c60`. A direct call after Accept Connection retains the
role at entry SP minus 40. After a mailbox wait, the word at SP minus 104
holds the return PC `0x1c7e` from `queue_receive`. The slave handler reads
the word for `0x042e` and `0x0c60`. Only the first of these reaches the
handler through HCI. The baseband dispatcher rejects `0x0c60` as an
unknown command. The [role listener](tests/diff_link_control.py) checks
both callers with synthetic inputs and compares the command events.
These values depend on frame reuse by the tested compiler. C does not
specify the contents of an unwritten local field.

[Policy commands](bluetooth/link_policy.c)
control role changes and [sniff negotiation](bluetooth/sniff.c). The
[receive window](bluetooth/sniff_window.c) grows around its nominal centre.
The controller carries a borrow from the bit offset into the slot clock.

### Classic link establishment

The [common decoder](bluetooth/lmp_receive.c) reads the transaction bit
before dispatching a packet to any of the role handlers. The primary
opcode is still shifted at this boundary. The argument of an Accepted
packet uses the unshifted number. The [decoder tests](tests/diff_lmp_receive.py)
exercise both transaction IDs, vendor commands, feature pages and the
outgoing connection sequence up to the link key request. For Test Control,
the allocation result belongs to the link current at allocation return.
The decoder clears the selected block, then looks up the destination
again after the ROM fill. The tests change the link at each call boundary
while interrupts are masked.

The decoder shares register allocation with the little-endian word
reader and the active eSCO check. Power decrease takes the low byte of the
controller result, then sends the minimum-power indication on the current
link. A vendor acknowledgement of command 102 sets bit 1 of the controller
update word at `0x4ecc`. The pending RF calibration byte at `0x4ec8` is
independent. The test seeds both fields and checks the intervening bytes.

The [master](bluetooth/lmp_master.c) and [slave](bluetooth/lmp_slave.c)
dispatchers share [link state helpers](bluetooth/lmp_machine.c).
They advance through multiple steps for one input. The initiator reloads
the stage on a negative host key reply before reading the next step.
A connected link can enter a role switch directly. Both paths are
checked against ordered reads and writes in the emulator. A role change
can pass the same input to the newly installed handler. The [role tests](tests/diff_lmp_role.py)
drive the slot timers through IRQ 28. The [sniff scheduler](bluetooth/sniff_schedule.c)
works in both native and link clocks and accounts for a second link.

The [incoming tests](tests/diff_lmp_slave.py) start at a radio link event,
wait for the HCI host to accept, then submit a peer challenge. The
controller defers its answer until the host supplies the key. A negative
reply rejects the challenge and allows the peer to initiate PIN pairing
on the same link. The SDK profile follows both paths to the encryption
change event. It also exercises the [outgoing paths](tests/diff_lmp_legacy.py)
through encryption with a stored key, a link key notification after PIN
pairing and a detach on an incorrect response. Both CPUs receive synthetic
addresses, challenges and keys. The tests compare the protocol, timer and
memory effects. They do not establish radio interoperability.

An incoming link can also initiate a local challenge on a host request.
The test checks the request event, ignores an unrelated command and waits
for the peer after sending the challenge. In the original dispatcher the
local PIN, local SSP and key-change stages share the default assertion.
The role tests stop at that boundary and check the stage and step already
written to the connection. They do not claim that these paths complete.

The [responder](bluetooth/lmp_pair_role.c) processes the remote confirmation
before consulting the local one. A peer decline still waits for a host
decision before reporting failure. A host decline sends a rejection only
after the peer confirms. The [confirmation tests](tests/diff_lmp_pair.py)
check the pending states and failure notifications in both directions.

The [numeric comparison test](tests/diff_lmp_association.py) connects an
initiator and a responder with different addresses and random inputs.
Each endpoint runs in two emulators. Before each transfer the test compares
the outgoing LMP packet byte for byte and forwards the rebuilt packet.
Each 31-packet exchange covers capability negotiation, public key fragmentation, the
number shown on both displays, host confirmation, DHKey checks and mutual
authentication. The test checks key notifications and workspace release.
The responder draws two nonces before sending its first commitment.
Starting at capability exchange, the test runs with each assignment of
baseband roles. The initiator determines the transaction bit on all 31
packets. Both [pairing handlers](bluetooth/lmp_pair_role.c) use the current
baseband role when supplying the addresses and nonces to the SDK.

### TWS channels

The [BR23 channel numbers](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/include_lib/btctrler/classic/tws_event.h)
identify a [ten-entry registry](reconstruction/tws_channels.ld) after
the Classic link manager. The [protocol handlers](bluetooth/tws_channels.c)
share it with private SBC, key and local media callbacks. Tests resolve the
original pointers to symbols and check all six callback slots per channel.
The layout link reproduces the entire 280-byte table, including null
entries and shared callbacks. The [audio tests](tests/diff_tws.py) also
check the arguments passed between callbacks. Media events 51 and 52
forward a pointer to the packet sequence byte, while event 53 acknowledges
the queue with an empty request.
The [key channel](bluetooth/tws_keys.c) alternates two 16-byte banks and
suppresses repeated sequence numbers. With interrupts masked, it copies
the selected bank using the count sampled before marking the sequence
as sent. After unlocking it reads the length of that same bank again.
The [tests](tests/diff_tws.py) switch banks immediately on return from
unlock and check the copied bytes and reported length separately.
On receive, the original advances by two bytes for every eight bytes
counted. The test checks the resulting actions in the system event queue. The
[SBC channel](bluetooth/tws_sbc.c) retains a message until acknowledgement.
Tests invoke these callbacks directly. Their presence does not establish
that this gamepad uses a TWS peer.

[Link synchronization](bluetooth/tws_link.c) snapshots a 44-byte record.
It suppresses unchanged state until a refresh and uses a separate countdown
for eSCO. Tests check both repetition rules, the map and exchange-memory
updates, and handling of power and slot requests. The sender always clears
the optional clock offset. With a nonzero offset the receiver would read
a frame pointer at the offset of `RadioLink.frame` from zero, inside RAM
code on this board. That branch has not been exercised.

[Link manager synchronization](bluetooth/tws_lmp.c) transfers 48 bytes
from the connection, preserving any active eSCO state. A four-byte
message starts a slot timer instead. The IRQ wakes the initiator or
posts a detach event for the peer, then drains pending receive packets.
The separate AFH channel has empty callbacks in this image.

[Power balance](bluetooth/tws_power.c) takes five consecutive high readings
to change state. The sender responds to a peer or a thousand empty polls.
The [synchronous call channel](bluetooth/tws_call.c) rejects repeats in an
eight-sequence window. The board links no callbacks into its registry.
The tests exercise history and reset only, without scheduling a callback.

The [data channel](bluetooth/tws_data.c) announces queued packets by
length, clock and sequence. A request can list up to eleven missing clocks.
At twelve it carries the count alone. A count of 255 flushes one audio
channel. Differential tests also check the eight-poll stall counter and
the 2, 4 and 5 KiB thresholds for switching between queues.

The [reply handler](bluetooth/tws_transfer.c) records missing clocks before
[fragmenting retransmissions](bluetooth/tws_transmit.c). Each packet holds
up to 679 bytes including headers. A single clock takes eight bytes from
the first fragment, reducing its payload from 647 to 639 bytes. The two
reserved bytes in the clock list keep their previous values when the pool
reuses a packet. The [tests](tests/diff_tws_data.py) reassemble 1,540 bytes,
check a one-byte continuation and [completion order](bluetooth/tws_complete.c),
and exercise exhaustion of the transmit pool.

The peer link is absent here. To exercise this code in isolation the test puts
an empty user queue at the offset of `RadioLink.user` from zero, in place
of eight bytes of P33 code that the test never calls. This setup changes
neither firmware binary. It does not model a working TWS radio.

The [local media queue](bluetooth/tws_media.c) allows three outstanding
frames. An acknowledgement covers every queued frame. In this build the
transmit path passes a null radio link. The resulting release of a fresh
packet writes through two zero list links into the first eight bytes of
RAM. The completion handler also posts to a missing `tws` task. Tests
check both effects in isolated emulator memory. The board does not set
up the TWS transmit pool in the controller startup test.

### Classic packet ownership

BR/EDR uses separate [transmit](bluetooth/lmp_packet.c) (3 KiB) and
[receive](bluetooth/bulk.c) (12 KiB) pools. The link manager also takes memory from the
receive pool. The two links have independent percentage limits. A receive
allocation checks the current usage before charging the complete block to
the link, so a single packet can push usage over the limit. With the transmit
pool full, the packet allocator waits on a semaphore. The test stops at
that wait and checks its arguments. It does not simulate radio transmission.

The common Classic section starts at the word-oriented random number
reader. Its 17 functions share short branches across the event, packet
and link manager modules. In particular the completion event jumps back
to the event encoder and the fixed-length random request jumps back to
the word reader. The layout link places the entire section at once.
The comparison still checks each function separately.

The [audio queue](bluetooth/audio_queue.c) counts announced L2CAP payloads
and completed packets held for the codec. Flushing a channel discards its
continuation fragments across intervening control packets, preserving other
traffic. The receive-space query returns zero every tenth pending retry.

The [link manager](bluetooth/lmp.c) uses two 144-byte connections. Its
request and response paths select the transaction bit from the local role
and the incoming transaction, respectively. Setup and detach requests set
separate flags before allocating a packet. The tests follow those requests
into the [control queue](bluetooth/baseband.c), including the 20-tick delay
on detach. Exchange-memory tests compare both TX descriptors, the control
and user queues, and cleanup of shared packets in test mode. Some fields
of the radio scheduler and link state are still unidentified.

The [Classic RX path](bluetooth/radio_rx.c) drains two DMA banks in toggle
order. It handles hopping and exit from sniff mode before the controller
mailbox. For ordinary ACL input it can keep a partial L2CAP frame on the
radio link. [Slot tracking](bluetooth/radio_tracking.c) runs at most once
per drain, even if both banks report synchronization. The receiver samples
the two RSSI words high first and uses the low sample to request a change
in peer power. [Radio tests](tests/diff_radio_rx.py) split a packet at every
byte after its header, observe its delivery through the link manager and
retry blocked banks after releasing memory. They check the 96-byte stack
frame on the ROM copy of both a start and a continuation. The drain still
differs in instruction selection and register allocation. A reentrant
drain preserves the busy latch without sampling either bank. With
`SI_RAM_ORDER=1`, the tests also compare individual reads and writes across
the two links, LMP connections, exchange RAM, ACL buffers and quotas.
Separate cases exercise receive status, supervision time, oscillator
feedback and power requests.

[ACL reception](bluetooth/acl_receive.c) retains the first fragment until
the L2CAP length is met. A new start replaces it. An oversized continuation
discards both buffers. Ready packets carry an HCI header in the last four
bytes of the receive descriptor. [Tests](tests/diff_acl_receive.py) check
the packet pointer, payload, queue links and the separate audio owner.
[Disconnect](bluetooth/lmp_release.c) can release timers and synchronous
resources while a host packet still holds up the final radio release.
[Two-link tests](tests/diff_radio_link.py) check both shared and independent
transmit descriptors and restore the remaining link's receive quota.

The [synchronous request decoder](bluetooth/lmp_voice.c) checks the
receive packet type against local feature bits. Counteroffers reuse
the voice record and retain its twin address. The two rates may differ.
Only the receive rate is checked here. After sending a rejection the
decoder looks up the voice record again before marking the failure. The
[responder](bluetooth/lmp_slave.c) limits the eSCO retransmission window
to two slots for EV3. Other receive types allow six slots on one link
and four on multiple active non-TWS links. [Negotiation tests](tests/diff_lmp_voice.py)
check both counteroffers, their replies and the controller mailbox.

[Voice setup](bluetooth/voice.c) allocates two pairs of DMA buffers,
programs packet types and lengths, and arms the first anchor. The
[emulated timer](tests/diff_voice.py) drives the [periodic handler](bluetooth/voice_packet.c)
through the clock interrupt. Tests compare packet lengths, the receive
status, CVSD and mSBC silence, alternating DMA banks, queue trimming and
[retry scheduling](bluetooth/voice_schedule.c) with one and two links.
Presence of these routines does not establish a product audio feature.

[Radio test modes](bluetooth/radio_test.c) use four packet limit tables.
The lookup falls back to the last entry of the selected group. The
[factory command](bluetooth/radio_fcc.c) reads all six parameter bytes
before updating the test link. The
[factory command tests](tests/diff_radio_test.py) compare both DMA banks,
the synthesizer configuration and the register sequence for all nine
packet choices. All radio ports are simulated.

### Classic radio timing

Classic [exchange memory](bluetooth/exchange.h) starts at `0x8d54`. Sixteen
schedule words select one of three 180-byte frames. Each active link owns
two 1 KiB receive banks. Frame pointers in the schedule and DMA descriptors
are offsets from the programmed exchange base. The first limit check in
`radio_frame_select` samples the live base. Only an offset of 2048 or more
triggers a second read before the assertion. The stock branches at
`0x1e241d0` and `0x1e241da` distinguish a transient offset from a persistent
fault. Each of the 16 slot writes takes a fresh sample. The [exchange tests](tests/diff_exchange.py)
check frame ownership through release, frequency order, gain limits, and
the slot mask the controller restores after an LE reservation.

[Adaptive frequency hopping](bluetooth/afh.c) maps up to three active
frames to hardware channel banks. The remapping table lists enabled even
channels first, followed by odd channels. The mask registers retain the
original bit order. [Tests](tests/diff_afh.py) compare register writes,
sniff timing, clock rollover and the slot interrupt that installs the map.
The [receiver](bluetooth/radio_sync.c) adjusts the slot offset when a
packet moves across a slot boundary.

The [Classic clock interrupt](bluetooth/classic_clock.c) checks link
supervision before dispatching the eight hardware timers. The radio raises
transmit power after 1,000 clock ticks without a packet. Sniff mode adds
6,400 ticks of grace to the timeout. [IRQ 28 tests](tests/diff_classic_clock.py)
follow delivery to the controller task and check the low bit of the callback
pointer that marks a timer for release.

The [Classic sleep client](bluetooth/classic_sleep.c) uses wrap-aware
ordering but an absolute difference for the sleep budget. Wakeup backs
the fractional clock off by one microsecond at phases 311 and 624.
[Power tests](tests/diff_classic_sleep.py) cover each phase boundary,
the interrupt handshake and overdue timers on both sides of a 16-bit wrap.
The linker merges the file mode `"r"` with the suffix of the sleep
client name `"edr"`. The match report counts the four bytes only once.

### Low Energy

The [radio](bluetooth/le_radio.c) addresses its 17 anchor words through
a command port. A PI32v2 `csync` separates the write data from its
command or the read command from its result. Each [frame](bluetooth/le_radio.h)
holds two transmit banks in field order. Empty packets update the header
and retain the previous DMA offset. The [radio tests](tests/diff_le.py)
compare both slots, port access order, held priorities and bank selection
against the factory image. They exercise the register interface without
simulating over-the-air timing.

The controller stores its active slot count immediately after the 0x2140
bytes of DMA memory. All eight instance flags are visible to the radio.
Only the first two have backing slots on this board. The RX and TX
pools reserve 2,492 and 4,756 bytes, including the two list heads and
the free block header. Their byte budgets fit eight and sixteen packets
before the allocator rounds each block up to a word. This leaves room
for seven 255-byte RX buffers plus a 248-byte tail, and fifteen 251-byte
TX payloads plus a 236-byte tail. The [slot tests](tests/diff_le.py)
fill both pools together and check that release restores both capacities.

[Slot setup](bluetooth/le_slot.c)
writes advertising defaults to the two DMA banks in halfword order.
Classic and LE use the same [transmit tables](bluetooth/radio_frame.c)
and Q20 oscillator correction. The [slot comparison](tests/diff_le.py)
checks both banks and the upper limit on the transmit index.
The [scheduler](bluetooth/le_scheduler.c) reserves the earliest deadline
using the highest priority across both slots. A held slot needs a lead
of 3 through 13 slots after the guard interval. The
[scheduling tests](tests/diff_le_schedule.py) check those bounds, a clock
reload during sampling and the alternation of scanning and initiating.
[Slot teardown](bluetooth/le_slot_release.c) resumes a suspended scan
or initiator after releasing its peer. The [event IRQ](bluetooth/le_event_irq.c)
shares a receive window adjustment between slots. A missed peripheral
event advances the window by 100 µs and extends it on both sides.
Tests cover the signed phase boundaries and the refusal to advance
when the carry would consume the remaining clock. The 920-byte handler
matches the factory image. The [IRQ test](tests/diff_le_schedule.py)
checks that an extended slot skips legacy completion and that a callback
can rebind a slot before the new priority is applied. The [link
test](tests/diff_le_link.py) changes the live counter at wraparound. Both
the immediate and deferred queues use the event number passed to the callback.
[Shutdown](tests/diff_le_worker.py) requires both DMA pools. It clears
transmit first and reloads the receive pointer after that call.

The [radio command handler](bluetooth/le_control.c) updates the live
connection options in four writes. For an initiating slot it programs the
instant before clearing the software flag, then checks the radio state
again. The [control tests](tests/diff_le.py) trace the writes, rebind the
slot during the last parameter read, and change the state at the instant
call. Commands 12 and 14 return without consuming arguments because the
controller does not enable LE privacy. BR23's `le_hw_ioctrl` identifies
command 20 as `__set_rf_debug`. Its index occupies the low halfword of
a PI32v2 argument slot. The test replaces the argument at the enable
register read and checks that the original value reaches the trigger.
The compiler reads a halfword here. The factory code reads a word and
narrows it after checking the register, so this 1236-byte range remains
open.

The [channel tables](bluetooth/le_timing.c) use offsets from 2402 MHz.
Both tables end with the three advertising frequencies. Data channels
skip 2426 MHz, which belongs to advertising channel 38. The [timing
tests](tests/diff_le.py) compare both tables, the peer address comparator
and signed 625 µs periods. The [connection scheduler](bluetooth/le_period.c)
chooses the window after the 11-bit advertising clock rolls over.
At clock 2047 the unsigned remaining count wraps and the scheduler
skips a window. Tests exercise that case and the 424-bit reload threshold.
[Receive tests](tests/diff_le_adv.py) exhaust
the packet pool and retry each bank. For a connected slot a free bank
still needs service when allocation fails. It keeps the old DMA offset
and the processor retains ownership until a buffer is available.
The [receive IRQ](bluetooth/le_rx.c) handles advertising differently.
It processes the bank opposite the current toggle and clears its DMA
offset on allocation failure. The completed packet still reaches the
receive queue. [IRQ tests](tests/diff_le_rx.py) exhaust each bank and
verify this handoff. Both TX and RX tests compare the complete DMA
register sequence including the temporary buffer addresses.

Both [control](bluetooth/le_submit.c) and [data](bluetooth/le_tx.c)
transmission build the same [packet header](bluetooth/le_submit.h).
The length limit is checked before allocation. If the transmit pool is
full, the firmware still writes the callback, header and length to RAM
offsets 8 through 14 before asserting. The SDK's `RF_ble.o` LLVM IR
contains the Jieli `allow-nullptr-deref` attribute. The corresponding
`-fallow-pointer-null` option on the two submitters preserves this
address-zero access on the BR23. An isolated [emulator test](tests/diff_le.py)
exhausts the pool and checks the seven bytes at assertion entry.

The [TX service](bluetooth/le_tx.c) reads the bank toggle and both empty
flags twice under the transmit lock. It accepts the second snapshot when
the toggle changes alone, with the first empty flag, or with both flags.
The controller services the selected bank first, then its peer. A scripted
frame exercises all 64 transitions and checks the order of reads, refresh
calls and lock changes. The RF code section follows the SDK's `RF_ble.o`.
PI32v2 keeps the status dispatch in that section. The ordinary text
section produces a separate lookup table.

The radio and link layer use different entry points to [allocate](bluetooth/le_alloc.c)
and [release](bluetooth/le_release.c) objects on the same system heap.
[Link tests](tests/diff_le_link.py) write a pattern through the radio
interface, return the block, then check that the link layer reuses the
address and clears the payload. Both emulated CPUs reach the controller
assertion loop when the heap rejects a marked size.

The [LE advertiser](bluetooth/le_adv_command.c) handles HCI commands 0x2006 and
0x2008 through 0x200a. The 15-byte HCI parameter record has no tail
padding. [Local address selection](bluetooth/le_adv_schedule.c) stores
the kind before looking up the address. An unknown kind leaves the six
address bytes alone. For [directed advertisements](bluetooth/le_adv_address.c)
the identity kinds 2 and 3 also override the peer kind. Two short calls
connect the scheduler to the local address helpers. Scheduling passes each
32-byte record by value. PI32v2 copies it 60 bytes below the entry stack
pointer and passes the copy's address. Live updates pass the host buffer
directly. The [controller](bluetooth/le_control.c) reads the common pointer
slot for both forms. The tests check both addresses, modify the response
during the first command and inspect all eight channel masks at the radio
boundary.
All five defined modes feed the same [radio scheduler](bluetooth/le_adv_radio.c).
The PDU builder writes the low bit of the address kind into TxAdd.
Only directed packets also replace RxAdd. The [packet tests](tests/diff_le_adv.py)
start with a nonzero header and exercise all four local and peer address
kinds, including both identity variants. Two transmit banks carry either
an advertisement and a scan response or two directed advertisements.
[Tests](tests/diff_le_adv.py) follow high duty cycle directed advertising
through the timer task, cancellation, slot release and LE Connection
Complete with status 0x3c after 128 ticks. Tests use valid HCI modes and
payload lengths.

The [peripheral](bluetooth/le_peripheral.c) receives scan and connection
requests. The [accept list](bluetooth/le_config.c) is queried separately
for scan requests (policy bit 0) and connections (bit 1). The filter
asserts on other PDU types before clearing the last decision. The RX
callback skips filtering for those types. A matching connection keeps
the advertising slot, switches to link callbacks and schedules a six-event
deadline. During the
[handoff](bluetooth/le_connection.c) the controller releases the sender
before claiming the lowest free handle. The [link tests](tests/diff_le_link.py)
exercise the filter policies, all eight sleep clock accuracy classes,
all 16 handles, exhaustion, data length negotiation and release. A separate
[advertising test](tests/diff_le_adv.py) clears the context in a release
hook and checks the resulting stores to PI32 RAM at zero. This isolates
the order of the pointer check without requiring a live race.

Starting with a zero count byte at `0xefce`, the factory worker writes 255
on registration and 254 on teardown. The list and bitmap still reflect
ownership. The same sequence occurs when starting from the registered
link layer and delivering the request through IRQ 38.

The [receive interrupt](bluetooth/le_rx.c) replaces each completed DMA
buffer before delivering the old packet to the active radio callbacks.
It returns the unused portion to the packet pool. [IRQ 38 tests](tests/diff_le_rx.py)
drive scan requests, connection setup and both receive banks through RTI.
The BR23 frame counter goes to offset 12 of the receive descriptor. The
payload starts at offset 25. These differ from the public SDK layout.
The RF section spans the anchor helpers, event handling and RX completion.
The last instruction in RX completion branches back to `le_hold`.
Packet trimming rounds the requested size up to a word. It asserts when
the request reaches the entire block size and returns a null pointer when
only the 24-byte header would overlap. The RX handler asserts on that
null result. Tests exercise both failures and the strict split boundary
using seven allocation sizes from the controller pool.

The [Central receive path](bluetooth/le_link.c) delivers ACL packets with
LLID 1 or 2. The BR23 SDK gates LLID 3 on Central control support. SI omits
that handler, represented by a disabled delivery callback in the controller
configuration. The [Peripheral handler](bluetooth/le_receive.c) processes
control PDUs independently. The [receive tests](tests/diff_le.py) exercise
all four LLIDs with the other header bits both clear and set.

[One-shot callbacks](bluetooth/le_watchdog.c) run at a radio event or wait
for the worker. [Link teardown](bluetooth/le_close.c) discards pending
receive callbacks, both event queues and outstanding ACL records in that
order. The controller saves each successor before detaching and freeing
the current entry. The [link tests](tests/diff_le_link.py) close a link
with three pending entries in each queue.

[LE startup](bluetooth/le_config.c) clears the accept and resolving lists,
initializes a 512-byte event pool and registers the link-layer worker.
The four halfwords at `0x4dfc` hold two pairs of transmit limits. Write
Suggested Default Data Length stores the requested octets and time without
changing the pair used for new links. On reset the controller substitutes
the supported maximum for each zero field and caps the two values at
251 bytes and 2120 microseconds.

The [link-layer worker](bluetooth/le_worker.c) drains one queued HCI event
per pass and one received packet per active slot. It checks the advertiser
before the links. The two RX-empty queries have separate result words, 56 and
60 bytes below the entry stack pointer. For each link the worker samples the
interrupt's 16-bit event counter once after delivery. An action can advance
the live counter without changing which later actions run in that pass.
Only distances 1 through `0x7ffe` modulo 65536 are still in the future.

A host ACL write can span multiple radio fragments. The worker reports a
completed packet only after the last fragment has been acknowledged.
In the [worker tests](tests/diff_le_worker.py),
a 62-byte write and a 9-byte write occupy four fragments at the initial
27-byte limit. The first two acknowledgements produce no HCI event. The
next two produce a single event with a count of two.

The [scheduled host test](tests/diff_hci_host.py) boots mode 20, raises
IRQ 38 with a `CONNECT_IND` and follows ATT requests through the real
`btctrler` and `btstack` queues. Both images advertise an ATT MTU of 23
for this profile. A Read By Type request for handles 22–40 still returns
all six characteristic declarations in one 44-byte ATT response. The
48-byte L2CAP packet occupies two radio fragments of 27 and 21 bytes.
The test acknowledges them separately and checks for one HCI completion.
After data length negotiation the peer accepts 100 bytes and sends up
to 70. The same response then fits in one transmit bank. Feature, version
and length replies wait on the control queue until the next radio IRQ.
Their acknowledgements release the DMA buffers without returning ACL
credits to the host.

A UART subscription puts the host to sleep for one tick between the
Write Response and the parameter update. Completing both TX banks
reports two packets. The simulated Central declines the requested interval
on signaling CID 5. The same version query is silent before subscription
and produces a notification afterward. Motor writes reach the two
`CompanionFeedback` bytes read by [Main](../main/display/board_client.c)
over SPI. The model supplies DMA data and completion flags at user-task
boundaries. It does not simulate radio propagation or verify on-air timing.

In direct mode, the mode status and four input notifications occupy
all five credits. Two packets are in the DMA banks and three in the
software queue. The user task processes another Main sample before
the host returns the first two credits. The following frame sends
that sample and then reports the mode change. Tests check the order
and contents of both banks, the queue and the completion events.

After a peer termination the host sends the four advertising commands
again. A [second peer](tests/hid_peer.py) gets the same connection handle.
It enumerates seven services and 16 characteristics, reads the 196-byte
HID Report Map in nine transfers and finds the UART subscription handle
from its UUID and descriptors. The exchange wraps both task queues. One
ACL message spans the last two words and the first word of the host ring.
The test checks those words against the packet pointer and byte count.
The host clears notification state while retaining the parameter request, so
another subscription waits one tick and sends no duplicate update. The
test then ends the link between two fragment acknowledgements and checks
that the remaining TX buffer is released exactly once.

[LE completion events](bluetooth/le_event.c) take the peer status from
different bytes for ordinary and extended rejections. A missing response
maps to status `0x22` for encryption and key refresh. The connection update
and remote feature handlers assert on that result. [Event tests](tests/diff_le.py)
exercise both event masks, the assertion paths and the six-address local
array on connection failure. BR23 writes only the first address.

There are two routes into the [LE commands](bluetooth/le_command.c).
The HCI transport carries a packed byte stream. The native dispatcher
passes the opcode, parameter pointer and length, even though this build
ignores the length in the LE handler. The handler shares register allocation
with `bt_read16`, keeping the status live over channel and handle reads.
A controller task message of type `0x400006` contains word arguments and
sometimes a pointer. Advertising changes on this route use independent
15-, 32- and 32-byte copies and produce no HCI completion. The [mailbox
tests](tests/diff_le_worker.py) observe the packed arguments before link
control. A key reply carries an 18-byte record, a rejection just the two-byte
handle. Both completions reload that handle after the call.
The [link command tables](bluetooth/le_link_command.c) describe procedures
as a sequence of outgoing packets, peer responses and transmit notifications.
HCI sends packed handles, while the mailbox supplies two aligned halfwords
for the hold command. The [procedure tests](tests/diff_le_procedure.py) check
both layouts, the five-slot queue, 40-second response timer, role and state
assertions and completion events. [Host reset](bluetooth/le_host.c) closes
active links before removing the worker and restarting the link layer.
The short branch from reset back to startup spans the link commands,
advertising configuration and ACL transmit path.

The [procedure dispatcher](bluetooth/le_pdu.c) uses two short calls
to look up the pending handle. Feature requests and key replies use
halfword loads from offsets 88 and 118 in the controller state.
The saved length request starts at byte 141 and its three words are
packed. The dispatcher advances the original link's queued step even
when the saved handle no longer names a link. Tests check both roles
and a stale handle with the same low byte as the live one.

[Response handling](bluetooth/le_procedure.c) distinguishes a plain
rejection from an unknown command and an extended rejection. The latter
two responses rewind the step before matching the opcode. A mismatch
keeps the earlier step, running timer and radio gates in place. Completion
uses a short call to the refresh event handler. Both parameter and channel
changes snapshot the event instant before issuing the radio command.
Tests replace it inside that call and verify that the callbacks still
receive the original values, including the unsigned wrap at zero.

The two control PDU entry points have different fixed argument counts.
Both size the fields first and restart the argument list only when
encoding a payload. The 48-byte buffer includes the opcode. The tests
capture all five radio submit arguments and verify that a 48-byte
payload reaches the assertion before overwriting the previous packet.
[ACL reception](bluetooth/le_link.c) writes a four-byte host header
into the receive descriptor. Only the continuation and first fragment
identifiers set the high byte of the handle. The dispatcher skips the
other two values, and the tests exercise the delivery function directly
to check that it preserves that byte.

The [peripheral packet handler](bluetooth/le_receive.c) schedules changes to
the connection parameters and channel map for the event preceding the instant.
An instant of zero must therefore match event 65535. The handler reads the
current event after decoding the instant. It retains the previous interval
before parsing a connection update but samples the old receive window after
the last parameter. The [packet tests](tests/diff_le_packet.py) change these
fields at the read boundaries and verify both peripheral role checks around
the incoming request copies.

The Classic and LE vendor commands share the [RF offset group](bluetooth/radio_offset.c).
LE reads the four offset bytes before checking calibration and samples the
save flag afterwards. With the flag set, the controller writes the old offset
to record 110 before applying the delta.
The [word reader](driver/random.c) copies up to four low bytes per
hardware sample and delays for ten iterations even after the last word.
[Port tests](tests/diff_bluetooth.py) vary the sample after each delay,
check the corresponding output prefix and verify the adjacent bytes for
every eight-bit length, including zero.

The tests model the random number and block cipher ports and the radio's DMA
completion flags. They do not establish over-the-air interoperability.

The [controller port](bluetooth/controller_port.c) bridges the Bluetooth
controller to the kernel timers, packet pool and power manager. A short
call from registration to the sleep hook places both ends of this group
in one code section. Registration rearms the sleep timer with interrupts
masked, then restores the caller's mask before allocating a client. The
[power test](tests/diff_sleep.py) checks both nested and ordinary calls
when allocation fails.

An [LE sleep client](bluetooth/le_sleep.c) can veto sleep if an event is
pending or a link update is imminent. The [deadline calculation](bluetooth/le_deadline.c)
limits skipped events to leave two events before an upcoming update.
The client requests a four-slot margin of 625 µs per slot and samples
the deadline again after the radio stops. On resume the
[shared radio clock](bluetooth/radio_sleep.c)
corrects the elapsed time using the RC calibration and the 12 MHz phase
counter. The LE port takes a signed slot adjustment and a separate
fractional remainder. The [sleep comparison](tests/diff_le_sleep.py) calls
the operations through a registered client and compares the complete
register trace, including countdown rollover, latency, channel hopping
and the 16-bit event counter. Hardware acknowledgements come from the test.

The [task table](system/task_config.c) gives stack sizes in words and
queue sizes in bytes. The task tests instantiate all nine configurations
in a fresh [heap](system/heap.c), compare their stack and mailbox allocations
and remove them again. They use test entry points to isolate scheduling
from the nine task bodies. Missing task metadata and a failed spawn both
request a P33 reset. The [fault tests](tests/diff_memory.py) stop at the
first reset write and check which arguments reached the scheduler.
No SI caller consumes a status from the task launch wrapper. Its private
interface returns void. The emulator also checks the zero left in R0 on
each successful start. The [termination wrapper](system/task_stop.c)
returns the SDK status, which its SI callers discard.
Mailbox tests exercise callback arguments,
results, semaphore notifications and cancellation. The ARM test follows
the Switch connect request through both SPI controllers to the real
`btmainstack` queue and checks the event consumed by the SI reader.

The [high resolution timer](system/timer.c) runs callbacks every two
milliseconds or a multiple of that interval. Before walking the dynamic
queues, it checks the SDK [static timer registry](reconstruction/timers.ld).
This board has no static entries. The [user timer](system/user_timer.c)
uses the same clock but leaves the sleep vote unchanged. A cancelled
high-priority timer still prevents sleep until the next dispatch.

The [timer task](system/task_timer.c) posts callbacks to their owning
task on the 100 Hz time base. Both schedulers share two preallocated
records before falling back to the heap. The
tests follow messages through real queues. With a missing owner queue,
the timer task posts to `app_core` and retries on the next scan. Two
successful posts deliver a one-shot callback twice in this scenario.
The tests switch the current task to drain the queue and make no claim
about the scheduling of this case on hardware.

The task and high-priority handlers use the same [release operation](system/timer_release.h).
The two schedulers share the BR23 system timer section, each with its own
release path. Both unlink under the interrupt
lock, return a static slot in the critical section and free a heap record
only after unlocking. The calls to the shared list and slot helpers
are short in the high-priority group and long in the more distant task
group. Tests check both paths, including removal of a queued callback
and reuse of a released slot. The [dispatch loop](system/timer_dispatch.c)
and [public wrappers](system/timer_api.c) keep the original branch widths.
Together the timer services occupy 1,754 contiguous bytes from
`0x1e2a538` through `0x1e2ac11`. This includes the Timer 1 setup code.
The [interrupt handler](system/timer_clock.c) is separate.

## Published experiments

[AltMugen's PASS262 notes](research/PASS262.md) describe the external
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
[the audit notes](research/README.md).
