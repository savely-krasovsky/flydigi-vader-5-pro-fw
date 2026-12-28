# PI32v2 builds and linker inputs

[SI 3.6.0.5](../README.md)

The [Makefile](../Makefile) builds three images. They share the same
[object order](../reconstruction/objects.mk), [compiler options](../reconstruction/compiler.mk)
and [retained interfaces](../reconstruction/exports.mk). The component
link also exposes the internal stages of the gamepad loop. The [SDK
rules](../sdk/Makefile.inc) supply optional library inputs. [Test
targets](../tests/Makefile.inc) run separately from compilation.

With the toolchain and dependencies installed, `make -C si image` works
without `si/tests/`, `si/research/` or the comparison tools `layout.py`,
`reference.sh` and `emulator.py`. Building still uses pyelftools and
the PI32v2 instruction tables from `pi32v2_emu.encoding`. Running
`check-image` also requires the test tree and CPU emulator.

## Which addresses matter

The public BR23 SDK gives us section names, registration rules and a
memory map. The exact Flydigi build flags, source files and link order
are unknown. The following checks distinguish the constraints on each
build.

| Scope | What fixes the placement | How to check it |
| --- | --- | --- |
| BR23 ROM and SDK | Mask ROM entry points, interrupt vectors, the aligned MMU table and the update area | [Link limits](../tests/layout_sections.py) and [MMU tests](../tests/diff/test_diff_memory.py) |
| SI 3.6.0.5 startup | Reset saves the loader parameters, clears the main BSS and copies the RAM image. The BSS clear excludes the stack and its guards, the saved handoff and the USB DMA buffers. | [Boot contract](../tests/boot_contract.py) and [reset comparison](../tests/diff/test_diff_reset.py) |
| Compatibility with 3.6.0.5 | Listener IDs include addresses. A search timeout includes six bytes of RAM code in an HCI event. A missing peer record can expose saved return addresses and a pointer to the file mode string. | [Classic IRQ tests](../tests/diff/test_diff_classic_irq.py) and [restart](../tests/first_boot.py) with only NOR retained |
| Byte identity | The [layout link](../reconstruction/layout.ld) also preserves the order of unrelated functions, string pools and alignment gaps. | `make -C si SDK=1 match` |

For a new module, use the [independent application](#independent-application)
or [development image](#offline-development-image). Put the C file in one
of the directories listed in `DIRS` in the [Makefile](../Makefile). Make
tracks the source list in each output directory, so adding or removing a
module triggers a new link. The [sample driver](../tests/link/development.c)
registers a startup function, a device, a sleep callback, an application
and a timer without editing the linker scripts. The component ELF has no
reset vector and exists for direct calls from tests.

## Layout image

After [setup](../README.md#tools-and-reference), build and boot the
layout image without the reference. These targets select the pinned BR23 SDK libraries.

```sh
make -C si image
make -C si check-image
```

The [linker script](../reconstruction/layout.ld) orders sections from the
recovered modules, runtime and SDK. It calculates function addresses
directly from the inputs. The [image builder](../tools/image.py) checks for
unresolved symbols, absolute imports into application flash and overlapping
loads. It places the ELF segments by physical address and fills gaps with
zeros. The first 64 bytes of the RAM copy come from the [debug guard](../driver/debug.c)
in `.data_magic`. The output `si/out/sdk/layout.bin` is a 217,948-byte raw program
for offline tests. It has no update container or hardware validation.

The [RAM copy](../reconstruction/data.ld) includes 128 bytes of
zero-initialized scheduler and radio state. The scheduler provides 56 bytes
in `.os_data`. Radio state uses 41 bytes in `.ble_ll_data`, `.classic_lmp_data`
and `.classic_rf_data`. The image builder supplies the remaining 31 bytes
for radio objects in `SHT_NOBITS` sections. [Reset tests](../tests/diff/test_diff_reset.py)
start with dirty RAM and verify each object against the original at the
kernel handoff. The boot test checks the corresponding bytes in each flat
image. The 128 bytes exclude alignment padding and remain outside the
exact range total.

The [boot test](../tests/image_boot.py) executes only the flat file. It uses ELF
symbols for breakpoints and checks. It boots eight times with simulated ROM,
peripherals, trims and populated VM records. Each run exercises HCI startup,
four Main transactions and forty gamepad frames. Run `make -C si compare-image`
after `reference` to compare with a second CPU running the original. The test
checks peripheral activity, HCI and SPI traffic, input and LED frames, and
selected RAM windows. It checks relocated pointers against the expected
symbols on both CPUs. See the [startup tests](../tests/diff/test_diff_dongle.py) and
limitations below.

`compare-image` also counts equal byte positions in the two flat files,
including coincident zeros. The count depends on section placement.
To [verify the factory image](verification.md#factory-image-identity),
use `make -C si SDK=1 match` for both the individual ranges and the complete
load image. Compare `si/out/sdk/layout.bin` directly with `work/si-reconstruction-v1.bin`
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
image nor the comparison maps are inputs to either firmware build.
The event registry computes IDs over pointers, so both links retain the
addresses of the two listeners and their task name. The linker also keeps
the file mode string `"r"` at the end of `"edr"`. Moving that string
changes [record 119](startup.md) at byte 22 on restart. Other code and
data can move. Use [`practical`](verification.md#test-the-independent-application)
to check cold boots, ARM interoperation and observable behaviour.

Run `make -C si IMAGE=application compare-image` for the boot
comparison and [HCI checks](../tests/diff/test_diff_hci.py)
on the independently linked ELF. They compare all 40 command descriptors,
including padding and the terminating bytes of their format strings, and
check the H4 callback table before exercising the transport. Pointer fields
are compared against the corresponding linked symbols. The layout tests
also require the original addresses.

The same target checks the controller worker list and the registered
[Classic RX and clock interrupts](../tests/diff/test_diff_classic_start.py) after
controller startup with RF calibration skipped. It also compares
[LE reservations](../tests/diff/test_diff_le_schedule.py), [radio commands](../tests/diff/test_diff_le.py)
and [worker dispatch](../tests/diff/test_diff_le_worker.py).
One connection test replaces the LLData record at the scheduling callback.
The access address and CRC have already been copied at that point. The radio
uses the updated window, interval, hop and channel map.

The 3.6.0.5 image copies its first 0x6194 bytes of RAM from flash on
reset. The [allocator](../system/kernel_state.c) and [clock limits](../driver/clock_plan.c)
use the BR23 SDK input sections
[`.mem_data`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_data.ld#L99)
and [`.clock_data`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/driver/cpu/br23/driver_lib.ld#L7-L9).
The four clock profiles retain the SI board's frequency limits.

The 4,480 bytes between those sections at 0x4fc4–0x6143 are zero in the
original image. Their original purpose is unknown. The independent links
use this interval for private writable state. Each static high-priority
timer moves the [application registry](startup.md#application-task) forward
by 16 bytes. Each application adds 32 bytes to the registry. The allocator
follows the last record, so both kinds of registration reduce the space
available for private data. The linker places initialized data first and
zero-initialized objects after it, preserving input alignment.
The flat image supplies zeros even for the latter because reset copies the
entire interval. The linker rejects any overlap with the clock limits.

This is a property of the reconstructed layout and the reset model. Externally
visible structures, DMA pools and fixed RAM addresses still have their original
contracts. The comparison linker keeps its own stock section placement.

### Offline development image

In the 3.6.0.5 SDFILE directory, the application area begins at flash offset
0x3000. The program starts at offset 0x30c0 and executes at 0x1e000c0.
The 0x3535c-byte program ends at
physical offset 0x3841c (exclusive), where the 0x370-byte `cfg_tool.bin` begins.
The normal image cannot grow past this boundary. The first protected range
ends at 0x39000. Space before VM at 0x7c000 is not assumed to be available.

Use `make -C si IMAGE=development image check-image` to build and exercise
`out/sdk/development.elf` and `out/sdk/development.bin`. This offline model
allows the linker to reserve `cfg_tool.bin` after the new program, keeping
both below 0x39000. The program can grow by at most 2164 bytes. Use
`check-image` for an expanded image. The stock comparison expects the
original length.

With the stock modules, `development.bin` and `application.bin` are identical
and each occupies 217,948 bytes. Both keep the stack allocator after the last
read-only table. The board services fit before the VM reader with six bytes
to spare. Putting the 236-byte allocator there first would push the services
to the end of flash and expand the image by 1,432 bytes.

If the board code shrinks enough, both groups fit before the VM reader.
If it grows, the development link can move the board services to the end
of the code area. The micro-ecc library can use the same space when the
radio grows. When both need to move, the library goes last and the services
fit after the radio tables in the space the library leaves behind. The
constant tables can share the RAM copy with private C state if the profiles
grow. Code stays in executable regions.

The integer PLL table shares the gap between the task code and the
storage backends. Small USB and controller tables sit near their users.
This leaves room for both `gamepad_service` and `host_acl` to reach their
original lengths in the fixed-size link. See `out/sdk/application.map` for
the current section boundaries.

The following measurements used revision [`423fc4f5`](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/commit/423fc4f5344ba57df56b1e729baa866134d792e8)
and compiler 20260730.1.
Each probe adds one C function or array to the native link with the same
LTO object. The numbers are extra input bytes accepted in each group.
Each single change starts from the unmodified development image. The combined
column records one build with all groups expanded at once. In both cases the next
two bytes of code or one byte of data failed to link. Actual capacity
depends on alignment, code generation and the other groups.

| Output group | Probe input | Single change | Combined |
| --- | --- | ---: | ---: |
| `.board` | `input/` function | 1436 | 1436 |
| `.radio` | `bluetooth/` function | 734 | 734 |
| `.profiles` | `usb/` function | 1568 | 1568 |
| `.system` | Other function | 2164 | 12 |
| `.application` | `base/` function | 1430 | 6 |
| `.tasks` | `system/` function | 2166 | 6 |
| `.usb_storage` | `mass_*` function | 4 | 4 |
| `.constants` | Read-only byte array | 2916 | 2048 |
| Private writable state | Uninitialized byte array | 4480 | 868 |

The combined build reused existing gaps for part of the 3,766 extra code
bytes, 2,048 table bytes and 868 bytes of zero-initialized state. Its flat
image reached 220,112 bytes, exactly the limit with the defaults included
in the protected area. The `.tasks` probe also uses alignment space before
the storage backends, so its input can grow more than the final file.

The separate development ELF and flat binary model only the program.
The build does not move the real file, update the directory or produce a
flashable package. A successful check proves neither physical boot support
nor the availability of flash beyond that range.

`make -C si check-development` links a separate test program with a
[sample history](../tests/link/development.c) and a
[Bluetooth notification encoder](../tests/bluetooth/notification.c).
This image occupies 220,100 bytes, leaving 12 bytes after the defaults.
The test checks that the RAM load actually moved. It executes a cold
start and a restart from the same [simulated NOR](storage.md#spi0-and-instruction-fetch)
with the defaults following the linked program. The sample registers a
callback through `platform_initcall`. The test checks that the startup
loop calls it exactly once per boot and that the device manager passes
the sample driver its 2 KiB lookup table. The 6 ms timer and third
application move the allocator forward by 48 bytes.

Selecting the sample application allocates the history from the heap.
With a 30 ms idle window, the low-power callback permits sleep until the
history contains data. Returning to `dongle` releases the buffer, restores
the original free byte count and permits sleep again. The test checks the
resulting ATT packets, both file size limits and one word beyond each.
Neither test module enters the regular images.

## Build and test the recovered code

These commands use the default profile without the SDK. Complete the
[SI setup](../README.md#tools-and-reference) first. `check-main` also needs
the [Main toolchain](../../main/README.md#build). The `diff` and `match`
targets require the reference application. The default `diff` checks a
Classic link through the outgoing challenge and the wait for a reply.
Use `SDK=1` to exercise the reply handler, which calls the BR23 library.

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

For the [HCI formats](../bluetooth/commands.c), [H4 callbacks](../bluetooth/transport.c)
and [ATT templates](../bluetooth/att.c), the compiler normally defers
private declarations until their first use. These modules use
`-femit-all-decls` to keep declaration order within each BR23 section.
The same option keeps the private [command buffer](../bluetooth/controller.c)
after the HCI state and the [saved tick count](../system/tick.c) between
the two public sleep controls.
Without this flag Clang emits `hci_set_sender` before the private H4
callbacks. The SDK archives and [Bluetooth linker script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btstack/btstack_lib_text.ld#L30-L37)
give us section names. The flag itself is a reconstruction choice.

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
units. The component build keeps separate entry points for direct tests.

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
The four functions then use native code generation. A change in length
moves following sections and changes references to them. For example,
the native receive loop is four bytes shorter.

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
`make venv` for `make format-check`, both at the root.

## Runtime and component tests

The default target builds `si/out/component.elf` from the C and
assembly modules and the pinned compiler libraries. It needs no factory
files, research experiments or SDK. It places code at
a separate address for testing. [imports.ld](../reconstruction/imports.ld)
lists fallback services for builds without the SDK. [rom.ld](../reconstruction/rom.ld)
defines mask ROM entries. The test CPU traps on an imported flash service
unless the test explicitly models its effects. A matched caller can still
refer to an unimplemented service at its known address.

[initial.c](../reconstruction/initial.c) defines the loader handoff,
pending mode record and shared controller workspace. [controller.h](../reconstruction/controller.h)
describes the fields and exposes the workspace address to packet writers.
[ram.h](../reconstruction/ram.h) gives tasks a word-aligned view of the same
`controller_memory` object and checks the field offsets. The [RAM script](../reconstruction/ram.ld)
checks that LED and wake state leave the mode and controller records at their
expected addresses. The [ACL pools](../bluetooth/bulk_pool.c) also have C
storage. The linker exports the end of each array for the buffer allocator.

Two gaps in the main BSS still have unknown owners. There are 12 bytes
between the end of the controller workspace at 0x8d48 and the start of
[Classic exchange RAM](../bluetooth/exchange.h) at 0x8d54. The known
exchange fields end at 0xa15c, leaving 2,048 bytes before the ACL pools
at 0xa95c. The [SDK script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btctrler/btctler_lib_bss.ld#L6-L18)
allows a `.bredr_rxtx_bulk` input here. The available archives do not
establish what SI placed in that space. The linker keeps both start
addresses explicit. Reset clears both gaps and neither consumes flash.

Both links use the R3 toolchain's `libc.a` and `libcompiler-rt.a`.
The linker loads the library members before assigning the BR23 mask ROM
addresses for six C library functions. This keeps the flash implementations
in the image even when calls go to ROM. The layout checks the two archives'
complete linked text spans (602 and 1,828 bytes) including the relocation
from double subtraction to addition. The runtime subtotal is part of the
exact code count. It measures library reuse, separate from both the vendor
Bluetooth SDK and locally reconstructed C.

[Runtime tests](../tests/diff/test_diff_runtime.py) enter these flash functions
directly in both CPUs. Python supplies independent results for overlap,
unaligned memory, string boundaries, binary64 arithmetic and conversions.
The tests also check the R3 result for invalid arithmetic and signed
conversion of very large values. The execution report includes these
direct probes even when application calls use a mask ROM entry instead.

## Include the BR23 Bluetooth libraries

```sh
make -C si SDK=1 all check check-main diff match
```

The [BR23 SDK headers](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23)
give the register and mask ROM names. The ROM addresses for copying,
comparing and clearing memory agree with the application.

The SDK profile writes to `si/out/sdk`. It uses the AC63 0.4.0 release and
the single-curve [micro-ecc](https://github.com/kmackay/micro-ecc/tree/2bc81fd84556f01768f37fa60e85f2187ac00c8a)
interface. [tools/setup.sh](../../tools/setup.sh) downloads them at the versions in
[toolchain.env](../../tools/toolchain.env) and verifies each by SHA-256. The
[build rules](../sdk/Makefile.inc) use JieLi's LTO linker for the R3 core. For an offline build supply
these files under `work/toolchain` before running Make.

| Source | Files relative to `work/toolchain` |
| --- | --- |
| AC63 BR23 | `br23/crypto_toolbox_Osize.a`, `br23/btctrler.a` |
| micro-ecc | `micro-ecc/uECC.c`, `micro-ecc/uECC.h`, `micro-ecc/LICENSE.txt` |

Keep the upstream license with any redistribution that includes the library.
No SDK archive is distributed here. See the [SDK comparison](../research/sdk/).

The [SSP](../sdk/ssp.c) and [Classic](../sdk/classic.c) adapters expose library
interfaces in `component.elf`. Resolving their imports during LTO keeps
the BR23 archive functions in order. Both firmware links [drop the eight
test entries](../reconstruction/startup.ld) after LTO. Their callers use
the SDK functions directly or inline the C adapters. The linker rejects
any live reference to a discarded entry. [ABI tests](../tests/diff/test_diff_bluetooth.py)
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
call displacements in `function_E3`. All [SDK ranges](../tests/factory/sdk.map)
match, including 6,922 bytes of code and 1,761 bytes of data. The same
toolbox appears in thirteen releases so these results cannot identify
the SDK version. The [SDK tests](../tests/diff/test_diff_bluetooth.py) check shifts,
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

`make -C si layout` links the available modules in the recovered order.
The [startup script](../reconstruction/startup.ld) sets the entry point,
places the RAM routines and defines the stack and reset boundaries.
Both firmware links use it. The [factory script](../reconstruction/layout.ld)
then orders flash sections starting at the reset vector. The linker
calculates symbol addresses from the sizes, order and alignment of the
inputs. For example, both VM write entry points branch to a shared append
routine in the same module. Linking its text as a unit preserves these
short branches.

The [BR23 SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23/sdk_ld.c#L373-L391)
aligns the interrupt stack and main BSS to 32 bytes. The stack sits
between two [four-word guards](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/cpu/br23/setup.c#L176-L187)
in `.stack_magic` and `.stack_magic0`. The loader handoff follows the upper
guard, keeping it intact when reset clears the BSS. The [initialized data](../reconstruction/data.ld)
follows the scheduler code. The end of the clock table determines how
many bytes reset copies into RAM. The factory image reserves this much
space immediately before `cfg_tool.bin`.

The main BSS includes the allocator's free list and stack records in
[`.mem_bss`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_bss.ld#L3-L8).
The [controller script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btctrler/btctler_lib_bss.ld#L34-L44)
groups HCI state in `.hci_controller_bss` and LE link state in `.ble_ll_bss`.
The [layout tests](../tests/test_layout.py) verify the sizes and positions
of the SI objects inside those groups, including the private event buffer.

SI keeps the four USB DMA buffers together after the BSS clear and before
the heap. The [endpoint](../usb/endpoint_config.c) and [HID](../usb/hid.c)
modules use the SDK names
[`.usb_ep0`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/cpu/br23/sdk_ld.c#L329-L332),
[`.usb_msd_dma` and `.usb_hid_dma`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/cpu/br23/sdk_ld.c#L382-L408).
The SDK examples use overlays for some of these buffers. SI gives each
buffer its own storage. The [boot checks](../tests/boot_contract.py)
verify the four addresses and sizes within `.bss.usb_dma`.

In the older BR23 SDK, the compiler splits the clock state in
`cpu.a:clock.o` into separate variables in
[`.clock_bss`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/driver/cpu/br23/driver_lib.ld#L21-L27).
The [divider declarations](../driver/clock.c) retain word alignment for
the byte and halfword fields. Two LTO variables remain separate. The
voltage scaling flag sits between the dividers and the selected profile,
and the last requested rate follows the published rates. The
[clock tests](../tests/diff/test_diff_clock.py) compare accesses to the entire 56-byte
block against SI 3.6.0.5.

The [SDK system script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_text.ld#L5-L117)
collects registrations from the modules that define them. For example,
[SDFILE](../storage/sdfile.c) emits its startup function pointer in
`.early.initcall` and its filesystem operations in `.vfs_operations`.
The [startup loop](../system/startup.c) walks the bounds supplied by
[ld](../reconstruction/init.ld). The charger uses `.device`, sleep clients
use `.lp_target` and the [record backends](../reconstruction/stores.ld)
use `.syscfg.2.ops` through `.syscfg.0.ops` in descending priority.

The script uses whole objects and section families where their order
matches. Individual selectors are still needed where the firmware
interleaves native objects and the merged LTO module. Within one selector,
ld visits matching sections in input order by default. Four families use
`SORT_BY_NAME` for lexical order. Use separate selectors when two inputs
must follow a specific sequence. The link rejects any unclaimed allocated
section or common symbol and checks the boundary with the RAM copy.
Without the SDK, the script reserves the space normally occupied by the
libraries and checks both ends of the imported function ranges.

Run `make -C si SDK=1 check-layout` to [test these section rules](../tests/layout_sections.py)
without a reference image. It repeats the native link using the existing
LTO object and checks rejection of an extra function, an unknown allocated
section and a common symbol. It also checks truncated records, padding
before an application and an extra static timer in the stock layout.
It extends LED and USB state up to their
reserved boundaries, then by one byte too many. It repeats the same
check at the interrupt vectors and bootloader update area in the two RAM
banks. Omit `SDK=1` for the link with imports.

The [independent application](#independent-application) has its own
subsystem order and room for private data. Use the [development
image](#offline-development-image) for code growth.

The [comparison ranges](../tests/factory/layout.map) and [SDK
ranges](../tests/factory/sdk.map) list half-open spans for verification
only. The [checker](../tools/layout.py) reads linked addresses, lengths
and contents from ELF symbols. A local copy of a helper is identified by
source file, as in `.text.bluetooth.packet_pool.list_insert_tail`.
Merged strings, registries and complete library sections are checked as
units. The linker's output `out/sdk/layout.map` records which input
contributed each section and can help diagnose an ordering change.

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
[component tests](../tests/test_clock.py) exercise the [variable-name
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
Each module supplies its own constants. The [catalog generator](../tools/catalog.py)
reads the direct fields of `FirmwareCatalog` and `ReportCatalog` from
the PI32v2 Clang record layout. Each field selects its input section
by name across both native and LTO objects. The [shared script](../reconstruction/catalog.ld)
checks the table sizes. The factory image aligns the catalog after the
board constants. The independent and component images retain its base
for the listener ID.
The [layout tests](../tests/test_layout.py) verify the name, address and size of every member.

The [initialized counters](../reconstruction/initial.h) include the Main
version and both tick sources. These C objects have checked field
offsets and initializers. The comparison covers each group as a whole,
including its internal padding. The PIN reply, startup clocks and tick
interrupt use the same definitions in the independent application link.

The compiler also groups constants of equal width. The linker keeps
each input pool together. The comparison checks the linked address,
length and bytes of each symbol independently. This covers the two serial characteristic UUIDs
without splitting the object sections.
