# SI research inputs

See [Ghidra setup](ghidra/) for the PI32v2 application map and processor
module revisions used to inspect the factory image. See
[coverage notes](coverage.md) for clock queries and VM branches that
remain outside the measured execution paths.

Keep experiments out of the firmware source list. Many files implement
alternatives or only the paths exercised by one fixture. For example the
common dispatcher in `maintainable/board_dispatch_select_native.c` hands
each handler a whole packet to check again. The factory code validates
once. The handler for group 3 of command 20 is missing from that experiment.

The original [PASS262 report](PASS262.md) and scripts use private inputs.
To replay them unchanged, ask the author for the following, subject to
permission to share. Short hashes identify the manifests in
[evidence-pass262-summary.json](evidence-pass262-summary.json) and
[evidence-direct-pass262.json](evidence-direct-pass262.json).

* `si-static-audit/matching-dot/native-pass66/batch66.py`, `pi32.py`,
  `differential_service.py` and the modules and metadata they import, including
  the function boundaries, RAM copy map and oracle setup.
* The PASS262 direct ledger (`fbef08f9`), the omitted source bindings and
  sources, symbol and relocation maps, linker and checks. The mixed manifest
  (`528f404c`) identifies the provenance of 1,859 providers. This historical
  replay is separate from the [current SI build](../README.md).
* The PASS246 execution manifest (`50c9a145`) and source for
  `typed-irq-model/irq_native.o`, `typed-rtos-pool/pool.o`,
  `typed-controller-pass218/ring20_extended_native.o` and
  `typed-controller-pass219/sha_full_native.o`. The read handler
  `typed-controller-pass203/le_read_native.c` needs an interface for the
  omitted packet templates.
* The SDK revision and configuration, library digests, memory layout and
  symbols. A device dump, private keys and redistributions of closed
  libraries are unnecessary.

The stock application is an independent test input. Neither a compiler nor
a firmware linker should consult it to fill a gap. Keep reference files,
maps generated from them and transient objects under ignored directories.

## Replaying the published compiler results

`audit.py` builds fresh objects. `link_pass262.py` gives the vendor linker
one input section at a time, with the original address from the ledger.
[pass262.map](pass262.map) records the named ABI bindings checked against
the reference and the fixtures. The direct experiments also spell addresses
in external symbol names. They keep their original compiler options. None
of those options configure the new firmware.

The linker uses the BR23 SDK's `--dont-complain-call-overflow` for relative
calls from flash through the instruction alias of RAM and ROM. Compare
`apps/hid/board/br23/Makefile` in the SDK. Both the symbol size and address
must agree. Only the bytes of the named function count, even where a
neighbour shares its section. The 92 matches contain 99 long jumps or calls
and 76 absolute loads with relocations. No bytes are masked or rewritten.
The application is read only by the checks. No linker script reads it.

The separate ELFs in `si/out/research/linked` can have overlapping
neighbours, missing callees and incompatible definitions. Do not concatenate
them. The counts describe exactly the published rows with source, leaving
the other 473 untested.

## SDK identification

[Build the BR23 HID examples](sdk/README.md) to compare the Bluetooth,
system and CPU libraries after link-time optimization. These experiments
are independent of both the PASS262 replay and the SI build.

## Comparing PI32v2 toolchains

Start with the [SI prerequisites](../README.md#tools-and-reference).
Keep each version and profile in a fresh output directory. Make tracks
changes to the sources but cannot detect a change of compiler executable.

The pinned JieLi Clang reports version 4.0.1. For the generic compiler
passes, see the upstream [LLVM](https://releases.llvm.org/4.0.1/llvm-4.0.1.src.tar.xz)
and [Clang](https://releases.llvm.org/4.0.1/cfe-4.0.1.src.tar.xz) sources.
In LLVM's `lib/CodeGen`, `MachineBlockPlacement.cpp` orders basic blocks,
`IfConversion.cpp` checks whether a target can predicate each instruction,
and `MachineLICM.cpp` moves instructions across loop boundaries.
Check the actual decisions with the pinned compiler's `-mllvm -print-after-all`
or the linker's `--plugin-opt=-print-after-all` for LTO. The upstream archives
lack the JieLi target. The independent [PI32v2 backend](https://github.com/tidelands/pi32v2-llvm/blob/114e4b7c8acf6bf17f43322755fb7574106e12df/README-PI32V2.md)
uses LLVM 23.1.8 and provides a separate reference for instruction forms.
None of these source trees are build dependencies.

| Upstream archive | SHA-256 |
| --- | --- |
| `llvm-4.0.1.src.tar.xz` | `da783db1f82d516791179fe103c71706046561f7972b18f0049242dee6712b51` |
| `cfe-4.0.1.src.tar.xz` | `61738a735852c23c3bdbe52d035488cdb2083013f384d67c1ba36fabebd8769b` |

For the [second code generation pass](../tools/lto_link.py), start at
`lib/LTO/LTOBackend.cpp` in the LLVM 4.0.1 tree. The call to
`WriteBitcodeToFile` at line 85 passes `ShouldPreserveUseListOrder=false`.
Reloading the saved module can therefore change which users of an
induction variable LLVM encounters first. The SI link restores three
use lists before requesting symbolic assembly. Compare the unscheduled
functions and their relocations against the native LTO object before
attributing any remaining difference to the target backend.

For the earlier Linux release, extract `common` and `pi32v2` from
[JieLi 20250324.1](https://jl-update.oss-cn-shenzhen.aliyuncs.com/jieli-linux-toolchains-20250324.1.tar.xz)
under `work/si/jieli-linux-toolchains-20250324.1`. Its archive SHA-256 is
`f686586bcfb45e0f0bb27fd2b39c7a7f313cb4f0e88a66a14da621ffa8225958`.
Run from the repository root.

```sh
old="$PWD/work/si/jieli-linux-toolchains-20250324.1/pi32v2/bin/clang"
make -C si OUT=out/local26 all match
make -C si OUT=out/local25 PI32_CLANG="$old" all match
make -C si OUT=out/sdk26 SDK=1 all match image out/sdk26/application.bin
make -C si OUT=out/sdk25 SDK=1 PI32_CLANG="$old" all match image out/sdk25/application.bin
work/si/venv/bin/python si/research/compiler/compare.py si/out/local26 si/out/local25
work/si/venv/bin/python si/research/compiler/compare.py --sdk si/out/sdk26 si/out/sdk25
```

The check compares each ELF entry point, the ordered load segments
(addresses, memory sizes, flags and contents) and the full range reports.
The SDK comparison also includes both packaged applications. Debug paths
and other ELF metadata outside the load segments can differ.

At `145d473d` both releases produced the same results in each profile.
This rules out a difference between those two toolchains for that source
tree. It does not identify the manufacturer's compiler.

## Storage of two-state flags

Run `python3 si/research/compiler/check_usb_flags.py` from the repository
root after installing the PI32v2 toolchain. The [standalone example](compiler/usb_flags.c)
uses two USB events to write a private byte and a suspend callback to
write a full status byte. The check prints optimized LLVM declarations and
the report gate from Linux 20260730.1. It needs no factory image or SDK.

The compiler can see every assignment to `detached`. It represents the
initial value 1 as `i1 false` and attachment as `i1 true`. Global merging
places the flag four bytes after the status byte. The report gate reads a
byte, toggles bit zero and tests it. Making the same flag volatile keeps
the initial 1 in an ordinary byte and removes the inversion.

The factory gate at `0x1e05068` reads offsets 96 and 224 from the controller
base and uses this inversion. The experiment explains a possible source
of the four-byte slots. It cannot recover the original declarations or
their ordering. The [firmware](../usb/endpoint.c) still tests the stored
link bit directly, including when other bits are set. The example contributes
no bytes to the match report.

## Clock and wake code generation

Run `work/si/venv/bin/python si/research/compiler/check_power.py` from the
repository root. The [probe](compiler/check_power.py) uses the checked-in
drivers and Linux 20260730.1 at `-Oz -g`. It builds temporary native objects
without the SDK or factory image. Use `make -C si all match` for the full
link, which also optimizes the sleep clock across translation units.

| Probe | Native bytes | Observation |
| --- | ---: | --- |
| `cycles-32` | 46 + 180 | Compare the threshold with the count |
| `cycles-16` | 46 + 182 | Reverse that comparison and extend the first quotient |
| `one-divider` | 56 | One unsigned hardware division |
| `two-dividers` | 66 | Branch between the two hardware divisions |
| `ordered-inputs` | 64 | Order the operands before one division |
| `guarded` | 70 | Guard a stopped clock, then predicate both C divisions |

At `0x1e0cc0a` the factory compares the count against the threshold.
Narrowing the parameter of [delay_exponent](../driver/sleep_clock.c)
reproduces all 46 bytes. It also inserts a 16-bit conversion after the
10,000 ns division. The actual link then grows `sleep_clock_set` from 182
to 184 bytes. The quotient fits because the divider returns zero when the
clock stops. The compiler cannot infer this bound from inline assembly.

In [clock_target](../driver/clock_plan.c) the requested rate is at most
the selected source limit. The clamped target is therefore at least the
request. The factory still predicates both division directions at
`0x1e2edb6`. The 64-byte `ordered-inputs` probe has the right length but
uses different operations. The [tests](../tests/diff/test_diff_clock.py) include a
stopped clock. Removing the guard from ordinary C would leave a zero
divisor undefined.

For [wake_pin_configure](../driver/wakeup.c), the factory paths at
`0x1e0b0de` and `0x1e0b102` request a reset. In the
[delayed reset test](coverage.md#wake-pin-selection) the USB fallback
continues with the low byte of the caller's R4 on both CPUs.
The BR23 header
`include_lib/driver/cpu/br23/asm/usb.h` in AC63 release v0.4.0 identifies
USB input bits 9 and 10 and high-threshold bits 13 and 14.
Both switches use the saved pad number. Only 63 and 64 reach the
auxiliary switch, so its default at `0x1e0b0de` cannot run through
this entry. Numbers 56–60 or 65–255 reach the USB default at
`0x1e0b102`. Neither board profile supplies those values. Record 123
chooses a table at `0x1e15258` or `0x1e15288`. Both tables route PA15
and D+ to channels 1 and 2. The [charger](../tests/diff/test_diff_charge.py)
configures AUX0 (63) on channel 7 and masks it again. The
[shutdown path](../tests/diff/test_diff_power_cycle.py) reuses the active table.

[Board startup](../tests/diff/test_diff_board_start.py) distinguishes a missing
`vm` directory entry from an erased partition. A missing entry causes
`sd_start` to request a P33 reset before SPI0 identification or wake
setup. With power held on in the emulator the scheduler reaches idle.
An erased 8 KiB partition with a valid entry takes the normal path.
The NOR driver erases both sectors and writes the current bank marker.
The default wake profile is active by ADC setup. These tests make no
assumption about how quickly physical power drops after a reset.
