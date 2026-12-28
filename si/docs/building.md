# PI32v2 builds and linker inputs

[SI 3.6.0.5](../README.md)

The [Makefile](../Makefile) builds three images. They share the same
[object order](../reconstruction/objects.mk), [compiler options](../reconstruction/compiler.mk)
and [retained interfaces](../reconstruction/exports.mk). The component
link also exposes the internal stages of the gamepad loop. The [SDK
rules](../sdk/Makefile.inc) supply optional library inputs. [Test
targets](../tests/Makefile.inc) run separately from compilation.

## Layout image

After [setup](../README.md#tools-and-reference), build and boot the
layout image without the reference. These targets select the pinned BR23 SDK libraries.

```sh
make -C si image
make -C si check-image
```

The [two-pass link](../tools/place.py) resolves the application from the
recovered modules, runtime and SDK. Only mask ROM calls, hardware and shared
RAM addresses remain external. The [image builder](../tools/image.py) checks for
unresolved symbols, absolute imports into application flash and overlapping
loads. It places the ELF segments by physical address and clears gaps, including the beginning
of RAM. The output `si/out/sdk/layout.bin` is a 217,948-byte raw program
for offline tests. It has no update container or hardware validation.

The [RAM copy](../reconstruction/data.ld) interleaves initialized data with
128 bytes of zero-initialized scheduler and radio state. The linker keeps
these objects in `SHT_NOBITS` sections separate from alignment padding.
[Reset tests](../tests/diff_reset.py)
start with dirty RAM and verify each object against the original at the
kernel handoff. The boot test checks the corresponding bytes in each flat
image. These objects have no load bytes of their own and remain outside
the exact range total.

The [boot test](../tests/image_boot.py) executes only the flat file. It uses ELF
symbols for breakpoints and checks. It boots eight times with simulated ROM,
peripherals, trims and populated VM records. Each run exercises HCI startup,
four Main transactions and forty gamepad frames. Run `make -C si compare-image`
after `reference` to compare with a second CPU running the original. The test
checks peripheral activity, HCI and SPI traffic, input and LED frames, and
selected RAM windows. It checks relocated pointers against the expected
symbols on both CPUs. See the [startup tests](../tests/diff_dongle.py) and
limitations below.

`compare-image` also counts equal byte positions in the two flat files,
including coincident zeros. The count depends on section placement.
To [verify the factory image](verification.md#factory-image-identity),
use `make -C si SDK=1 match` for both the individual ranges and the complete
load image. Compare `si/out/sdk/layout.bin` directly with `work/si/app.bin`
using `cmp` after `make -C si image`.

## Link checks

A long PI32v2 jump or call has a signed 22-bit displacement in halfwords
relative to the next instruction. The PC wraps at 25 bits. A call near
the end of flash can therefore reach low RAM even when the linker reports
overflow on the linear difference. The build uses the SDK linker option
`--dont-complain-call-overflow` and retains relocation records in the ELF.

After each link the [address check](../tools/relocations.py) decodes long
calls and jumps, immediate address loads and data pointers. Each target
must equal the symbol value plus its addend. Unsupported relocations in
loadable sections and mismatched targets fail the build. The check does
not need a factory image. Branches resolved inside a translation unit
without a relocation and indirect calls are outside its scope. Relocation
metadata stays out of the flat image.

## Independent application

For the independent application, run
`make -C si IMAGE=application image check-image`. The simpler
[linker script](../reconstruction/application.ld) groups modules by subsystem
and writes `si/out/sdk/application.bin`. Building and booting this file
requires the local toolchain, SDK inputs and emulator. Neither the factory
image nor the two research maps (`layout.map` and `sdk.map`) are inputs.
The event registry computes IDs over pointers, so both links retain the addresses of the two listeners and
their task name. For this link, section placement and call destinations
can change. Use [`practical`](verification.md#test-the-independent-application)
to check cold boots, ARM interoperation and observable behaviour.

Run `make -C si IMAGE=application compare-image` for the boot
comparison and [HCI checks](../tests/diff_hci.py)
on the independently linked ELF. They compare all 40 command descriptors,
including padding and the terminating bytes of their format strings, and
check the H4 callback table before exercising the transport. Pointer fields
are compared against the corresponding linked symbols. The layout tests
also require the original addresses.

The same target checks the controller worker list and the registered
[Classic RX and clock interrupts](../tests/diff_classic_start.py) after
controller startup with RF calibration skipped. It also compares
[LE reservations](../tests/diff_le_schedule.py), [radio commands](../tests/diff_le.py)
and [worker dispatch](../tests/diff_le_worker.py).
One connection test replaces the LLData record at the scheduling callback.
The access address and CRC have already been copied at that point. The radio
uses the updated window, interval, hop and channel map.

The 3.6.0.5 image copies its first 0x6194 bytes of RAM from flash on
reset. Ordinary C objects with private writable state share the unallocated
0x4fc4–0x6143 interval between the allocator and the clock limits. The 4480
bytes there are zero in the unmodified image. The linker places initialized
data first and zero-initialized objects after it, preserving input alignment.
The flat image supplies zeros even for the latter because reset copies the
entire interval. The linker rejects any overlap with the clock limits.

This is a property of the reconstructed layout and the reset model. Externally
visible structures, DMA pools and fixed RAM addresses still have their original
contracts. The comparison linker keeps its own stock section placement.

### Offline development image

In the 3.6.0.5 SDFILE directory, the application area begins at flash offset
0x3000 and execution starts at 0x1e000c0. The 0x3535c-byte program ends at
physical offset 0x3841c (exclusive), where the 0x370-byte `cfg_tool.bin` begins.
The normal image cannot grow past this boundary. The first protected range
ends at 0x39000. Space before VM at 0x7c000 is not assumed to be available.

Use `make -C si IMAGE=development image check-image` to build and exercise
`out/sdk/development.elf` and `out/sdk/development.bin`. This offline model
allows the linker to reserve `cfg_tool.bin` after the new program, keeping
both below 0x39000. The program can grow by at most 2164 bytes. Use
`check-image` for an expanded image. The stock comparison expects the
original length.

The fixed-length application puts the stack allocator after the last
read-only table. The idle poll fits beside the USB storage worker. This
leaves room for the full gamepad loop before the VM reader while keeping
the initialized data at its original RAM offsets.

In the development link the stack allocator follows the board code.
The linker can move either the board services or the micro-ecc library
to the end of the code area. If both need space, the library goes last,
and the board services follow the radio tables in the space the library
leaves behind. The remaining constant tables can share the RAM copy with
private C state if the profiles grow. Code stays in executable regions.

The integer PLL table shares the gap between the task code and the
storage backends. Small USB and controller tables sit near their users.
This leaves room for both `gamepad_service` and `host_acl` to reach their
original lengths in the fixed-size link. See `out/sdk/application.map` for
the current section boundaries.

For comparison, the following measurements used revision `6da3261`,
extra C objects and the 20260730.1 compiler. Each single change started
from the same application. The combined column records one build with all
groups expanded at once. The figures depend on that revision's section
alignment and compiler output.

| Output group | Single change | Combined |
| --- | ---: | ---: |
| `.board` | 2018 | 2018 |
| `.radio` | 2136 | 2136 |
| `.profiles` | 2040 | 56 |
| `.system` | 2348 | 232 |
| `.application` | 26 | 26 |
| `.tasks` | 88 | 88 |
| `.usb_storage` | 84 | 84 |
| `.constants` | 2477 | 2048 |
| Private writable state | 4480 | 428 |

The combined build reused existing gaps for part of the 4640 extra code
bytes, 2048 table bytes and 428 bytes of zero-initialized state. Its flat
image reached 220112 bytes, exactly the limit with the defaults included
in the protected area.

The separate development ELF and flat binary model only the program.
The build does not move the real file, update the directory or produce a
flashable package. A successful check proves neither physical boot support
nor the availability of flash beyond that range.

`make -C si check-development` links a separate test program with a
[sample history](../tests/link/development.c) and a
[Bluetooth notification encoder](../tests/bluetooth/notification.c).
It executes a cold start and
a restart from the same [simulated NOR](storage.md#spi0-and-instruction-fetch)
with the defaults following the linked program. Calls after startup exercise
a 2 KiB lookup table, initialized state, a zero-initialized history and
the resulting ATT packets. The test checks both file size limits and one
word beyond each. Neither test module enters the regular images.

## Build and test the recovered code

These commands use the default profile without the SDK. Complete the
[SI setup](../README.md#tools-and-reference) first. `check-main` also needs
the [Main toolchain](../../main/README.md#build). The `diff` and `match`
targets require the reference application.

```sh
make -C si
make -C si check
make -C si check-main
make -C si diff
make -C si match V=1
```

The [BR23 HID project](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/apps/hid/board/br23/Makefile)
uses `-Oz -g`. On the pinned compiler, debug information also affects code
generation. For example, the four [slot mask routines](../bluetooth/slots.c)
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
[`hid_set_report`](../usb/features.c).

The [outgoing](../bluetooth/lmp_master.c) and [incoming](../bluetooth/lmp_slave.c)
Classic link dispatchers each have a separate LTO pass. Clang first optimizes
each state handler, then the LTO pass inlines those handlers into the retry
loop. Including the dispatchers in the main pass can reorder functions from
the controller archive. The R3 linker also reserves a register for position
independent code when invoked with `-r`.

The build keeps each compiler object via `--plugin-opt=obj-path`. Only the
temporary link for that object permits missing callees. Its temporary
`.o.elf` is never used as an input. The ordinary links resolve the original
relocations in the compiler object and run the same [address checks](#link-checks)
as for other modules.

The [link event sender](../bluetooth/link_event.c) closes the variadic cursor
before the fourth argument reuses its slot. Clang normally keeps a pointer
to the record in a register across the loop. The [cursor pass](../tools/cursor.py)
repeats the same field address calculation at `va_arg` in the optimized LLVM
input. The backend can then use the stack pointer directly. The pass adds
no memory access and reads no firmware or layout data.

The [HCI host](../bluetooth/host.c) is a C task with a 380-byte frame.
The [host scheduling pass](../tools/host_schedule.py) takes Clang's assembly
before the assembler sees it. It moves the event blocks ahead of ACL
dispatch, retaining the jump table labels and all call relocations. The
cuts follow unconditional jumps. The pass also assigns callee-saved registers,
exchanges two spill slots and schedules independent loads. The peer loop
temporarily reuses registers after the reply pointers have been spilled.
The R3 assembler otherwise shortens wide spills and chooses different
immediate forms. The pass encodes these operations from their operands.

The [Bluetooth main task](../link/bluetooth.c) uses an 80-byte frame.
Its [scheduling pass](../tools/bluetooth_schedule.py) places chains of
Clang basic blocks, retaining the original successors when a branch
changes direction. The C task supplies the report policy, pacing, state
updates and message tables. The pass uses compiler labels throughout.
Neither pass reads the factory image, a linked binary or the comparison
report. Both use the same [assembly helpers](../tools/task_assembly.py)
to select R3 instruction forms.

During USB detach, the Bluetooth task holds its controller pointer
in r2 across the call to `board_disconnect_usb`. The final ELF check
verifies that the wrapper tail-jumps to `usb_disable` and that the leaf
uses only r0 and r1. If a new USB driver needs more registers, build
with `make -C si -B SDK=1 BT_USB_IPRA=0 image` to keep that pointer in
the compiler's callee-saved r6. Use `-B` again when switching back.

Each pass checks a digest of the compiler's unscheduled input, excluding
source locations and paths. This limits the register assignment to the
verified live ranges. A changed function or an additional symbol falls
back to ordinary C compilation. The scheduled object keeps line numbers
and unwind information. Variable location lists refer to the old registers
and are omitted. Both paths work without the original firmware.

The [LTO link](../tools/lto_link.py) schedules the inlined
[gamepad loop](../tools/gamepad_schedule.py),
[ACL dispatcher](#acl-dispatch),
[Classic RX interrupt](../tools/irq_schedule.py) and
[receive loop](../tools/radio_schedule.py). Their C functions
share register allocation with callers and helpers in other translation
units. The native probe measures their sizes. The component build keeps
separate entry points for direct tests.

For the final links the JieLi plugin saves the optimized module immediately
before code generation. LLVM 4 omits the order of uses when writing this
bitcode. Three `uselistorder` directives restore the induction-variable
choices in the LE and motion loops. Clang emits symbolic assembly from
this module with interprocedural register allocation enabled. The
[R3 assembly pass](../tools/lto_assembly.py) identifies each function by
its compiler output, including its branches and jump tables. An edit
that changes this output skips that function's schedule.

The assembler reads the result before the final link. All section alignments
must stay fixed. The receive loop grows from 1,450 to 1,454 bytes when
the slot stays in r12 across TX refill and the two rearm paths reload
their controls separately. All other section lengths must stay fixed. The build checks symbol
definitions and relocation targets, including their multiplicities.
Every other section must also retain its payload and relocation offsets.
If these comparisons fail, the build retains the native link. All inputs
come from the current compilation. The factory image is only needed
for comparisons and reference tests.

Instruction locations follow the C source. Variable locations in the
scheduled functions are suppressed because registers can change. For a separate
build with the original LTO debug information and register allocation,
run `make -C si SDK=1 OUT=out/native LTO_SCHEDULE=0 image`. Switching
`LTO_SCHEDULE` in one output directory relinks the requested final images.
The native layout differs in the four scheduled functions.

The linker feeds the prepared IR to Clang on standard input, keeping the
temporary directory out of the ELF file symbols. Debug paths for built-in
headers also use the checkout layout when `F5_TOOLS` is a symbolic link.
Use the same relative `OUT` path when comparing ELF files across checkouts.
Some generated source names in the debugging information include that path.

### ACL dispatch

The ACL entry point takes its packet fields from
[`host_acl.c`](../bluetooth/host_acl.c). The compiler inlines signaling,
pairing, ATT and report handlers into one function. The
[register assignment](../tools/acl_registers.py) uses live intervals in
Clang's block order. Assignments within one operation are simultaneous so
that two registers can exchange roles. The [scheduler](../tools/acl_schedule.py)
then orders the cases and splits shared paths. For example, the final
fragment combines the saved error bit with the full-buffer predicate
before entering the common response handler. The 18-byte catalog copy
loop moves beside the other response loops. The seven jump tables still
refer to local labels. Clang's assembler resolves those labels and the
linker resolves the calls.

The [drag step](../profile/step.c) uses signed hardware division because
the duration can be zero. Clang emits a branch around the inline divisions.
Before assembly, the [predicate pass](../tools/predicate.py) converts that
branch into a register comparison guarding up to four shifts and divisions.
It rejects unexpected operations or labels. The pinned PI32v2 encoder selects
the signed 12-bit comparison and preserves the two-address adds that the
assembler otherwise expands. The operands come from Clang's assembly.

The same pass measures `track_release` from a native compile of
[track.c](../profile/track.c). The linked definition stays in LTO so the
button scanner can reuse registers across its calls. Each link puts
`track_load_step` immediately after it. The [link check](../tools/relocations.py)
verifies the short tail jump against the final address of `track_release`.
Neither the pass nor the compiler reads the reference image.

Install the repository's formatting tools with
`make venv` at the root for `make -C si format-check`.

## Runtime and component tests

The default target builds `si/out/component.elf` from the C and
assembly modules and the pinned compiler libraries. It needs no factory
files, research experiments or SDK. It places code at
a separate address for testing. [imports.ld](../reconstruction/imports.ld)
lists fallback services for builds without the SDK. [rom.ld](../reconstruction/rom.ld)
defines mask ROM and shared memory addresses. The test CPU traps on an imported
flash service unless the test explicitly models its effects. A matched caller can still refer to an
unimplemented service at its known address. The linker owns one controller
workspace at `0x7310`. [controller.h](../reconstruction/controller.h) describes
the known fields and exposes the workspace address to packet writers.
[ram.h](../reconstruction/ram.h) defines its word-aligned storage for tasks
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

[Runtime tests](../tests/diff_runtime.py) enter these flash functions
directly in both CPUs. Python supplies independent results for overlap,
unaligned memory, string boundaries, binary64 arithmetic and conversions.
The tests also check the R3 result for invalid arithmetic and signed
conversion of very large values. The execution report includes these
direct probes even when application calls use a mask ROM entry instead.

## Include the BR23 Bluetooth libraries

```sh
make -C si sdk
make -C si SDK=1 all check check-main diff match
```

The [BR23 SDK headers](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23)
give the register and mask ROM names. The ROM addresses for copying,
comparing and clearing memory agree with the application.

The SDK profile writes to `si/out/sdk`. It uses the AC63 0.4.0 release and
the single-curve [micro-ecc](https://github.com/kmackay/micro-ecc/tree/2bc81fd84556f01768f37fa60e85f2187ac00c8a)
interface. The [build rules](../sdk/Makefile.inc) verify each download by SHA-256
and use JieLi's LTO linker for the R3 core. For an offline build supply
these files under `work/si/lib` before running Make.

| Source | Files relative to `work/si/lib` |
| --- | --- |
| AC63 BR23 | `crypto_toolbox_Osize.a`, `btctrler.a` |
| micro-ecc | `micro-ecc/uECC.c`, `micro-ecc/uECC.h`, `micro-ecc/LICENSE.txt` |

Keep the upstream license with any redistribution that includes the library.
No SDK archive is distributed here. See the [SDK comparison](../research/sdk/).

The [SSP](../sdk/ssp.c) and [Classic](../sdk/classic.c) adapters expose library
interfaces in `component.elf`. Resolving their imports during LTO keeps
the BR23 archive functions in order. Both firmware links [drop the eight
test entries](../reconstruction/probes.ld) after LTO. Their callers use
the SDK functions directly or inline the C adapters. The linker rejects
any live reference to a discarded entry. [ABI tests](../tests/diff_bluetooth.py)
compare both forms with the same SDK calls in the original.

Secure Simple Pairing selects the association
model and transfers both coordinates in three 16-byte packets. Tests check
355 capability combinations, the acknowledgements on an open ACL link,
all 20 passkey rounds, and accepted and rejected checks in each mode.
The [role handlers](../bluetooth/lmp_pair_role.c) also run together. In the SDK
profile neither test ELF requires a service at an absolute address in the
factory application. This says nothing about omitted code with no incoming
references or the position of the routines in flash.

The [key agreement adapter](../sdk/curve.c) uses the P-192 build of micro-ecc
with `uECC_SQUARE_FUNC=0`. The [AC63 0.4.0 configuration](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/crypto_toolbox/micro-ecc/uECC.h#L10-L20)
sets both options, even though its compiled toolbox supplies the newer
multi-curve interface. This source revision predates runtime curve selection.
With the shared secret adapter first, LTO emits the helpers in the order
used by the original. Both adapters and the library share a code section
so the assembler can choose short calls. All 20 functions (2,386 bytes)
and three constant sections (96 bytes) match at their original addresses.
Several upstream revisions produce the same code in this configuration.

The bare-metal fallback in that release has no entropy source.
The [BR23 port](../sdk/br23-random.patch) provides one byte per hardware read
in a build-directory copy of the C source. The downloaded file stays
unchanged. The controller's 24-byte parameter section is linked separately
from `lmp.o` to avoid pulling in stereo audio policy. A loopback test
compares both outputs and the 24 register reads on each CPU.

The link pulls `authentication.o` from `btctrler.a`. Both profiles use
the reconstructed C implementations of the assertion handler, byte order
conversion, controller packet formatting and receive pool allocation.
See `si/out/sdk/layout.map` for library membership.

The [BR23 build](../sdk/Makefile.inc) extracts `bigint.o` from the
[AC63 archive](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/liba/br23).
The [counter adapter](../sdk/counts.py) works on the textual LLVM input
before LTO. In `bi_free` and `comp_right_shift` it rewrites the comparison
`n - 1 > 0` as `n > 1`.
The SDK marks both signed decrements `nsw`, so the two predicates agree
for every defined result. Both decrements and their uses in the store
and loop remain intact. The build requires one substitution per function.
Compare `out/sdk/sdk/bigint.ll` and `out/sdk/sdk/counts.ll` under `si/` to
inspect the two changes. The downloaded archive stays unchanged.

The two comparisons restore six bytes in the bigint section. This puts
the remaining functions at their original addresses and restores the
call displacements in `function_E3`. All [SDK ranges](../reconstruction/sdk.map)
match, including 6,922 bytes of code and 1,761 bytes of data. The same
toolbox appears in thirteen releases so these results cannot identify
the SDK version. The [SDK tests](../tests/diff_bluetooth.py) check shifts,
serialization, shared references and block reuse against the original.
They also verify shifted values with Python integers and check two small
binary polynomial products and remainders.

The tests compare both sets of four adapter calls against the original
library ABI with synthetic inputs, including the receive pool contents
after each Classic operation. They also check SHA-256 against Python's
hashlib at padding boundaries and HMAC-SHA-256 against
[RFC 4231, case 6](https://www.rfc-editor.org/rfc/rfc4231#section-4.7).
The SDK profile uses the same RAM and ROM definitions as the default link.

## Linking at recovered addresses

`make -C si layout` links the available code at the recovered addresses.
[The layout](../reconstruction/layout.map) lists half-open ranges. When a module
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

LTO function sizes first appear in the probe. When two entries contend for
an address, [placement](../tools/place.py) reserves the ones that fit their
original spans before trying longer neighbours. This preserves the SPI
pending test used by both the LED and Main interrupts.

The BR23 SDK optimizes clock queries with constant names. The
[clock lookup](../driver/clock_lookup.h) uses the same JieLi attribute as
`clk_get` in the [AC63 SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0).
In `cpu/br23/liba/cpu.a`, the LLVM function in `clock.c.o` has the
`always-inline-when-const-args` attribute. The build has no dependency on
that archive. This object also declares `strcmp` as `readonly`. Our
freestanding C headers omit that information, so the ROM declaration in
the clock interface uses the C compiler's `pure` attribute. It can read
memory, including both strings, but does not change the clock registers
or write memory. Even a constant query runs ROM comparisons. The
[component tests](../tests/component_clock.py) exercise the [variable-name
entry](../driver/clock_name.c) and check the order and address of every
name in the [literal pool](../reconstruction/literals.h). The firmware
only needs constant queries. [SPI tests](../tests/test_bus.py) check
the inlined lookup and peripheral rate selection on all three links.

The [constant table](../reconstruction/catalog.h) starts at 0x1e14570.
Clock lookups use the first three-byte name eight bytes into the table.
ATT packet builders, SPI setup, Switch replies and Timer 1 divisors use
the same base. Two USB handshake packets precede the
[report maps](../reconstruction/report_catalog.h) at 0x1e1557c. The USB
descriptor selector uses that second base. The Switch startup code reads
the factory page between the maps using the first base. The last report
descriptor ends at 0x1e158c5. The four Bluetooth inquiry responses start
there, without any alignment gap. The Switch MCU checksum lookup uses
the first base plus 5,973 bytes. The AES S-box follows the checksum table
at 0x1e15dc5. Both the key schedule and the block transform index it from
the first base. The linked table ends at 0x1e15ec5, covering 6,485 bytes
and omitting the trailing C structure padding.
Each module supplies its own constants. The [catalog script](../reconstruction/catalog.ld.in)
orders the input sections in both the component and standalone links.
Make substitutes the output directory in native object names. The layout
link places each constant separately and checks its size against the map.
The [layout tests](../tests/test_layout.py) verify the address of every member.

The [initialized counters](../reconstruction/initial.h) include the Main
version and both tick sources. These C objects have checked field
offsets and initializers. The comparison covers each group as a whole,
including its internal padding. The PIN reply, startup clocks and tick
interrupt use the same definitions in the independent application link.

The compiler also groups constants of equal width. The plan keeps a
constant pool together when every object has a matching size and relative
offset. The comparison checks the linked address, length and bytes of each
symbol independently. This covers the two serial characteristic UUIDs
without splitting the object sections.
