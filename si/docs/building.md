# Build and memory layout

[SI 3.6.0.5](../README.md)

The [Makefile](../Makefile) links every C file in the directories of `DIRS`, and
the [image builder](../tools/image.py) flattens the ELF into `si.bin`, the raw
program that the loader starts. The build needs neither the factory image nor
`si/tests/`.

## Compiler options

The options are those of JieLi's
[BR23 HID project](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/apps/hid/board/br23/Makefile).
Each function and object has a section of its own, and the linker drops the ones
that nothing refers to.

A few objects need more:

* Low RAM starts at address zero, so a null packet or link is still a place
  that the controller of the SDK reads or writes before it asserts. The objects
  that do so are compiled with `-fallow-pointer-null`.
* `context_irq` has saved every register when it calls `stack_switch`, which
  must therefore save none. The Makefile forces the attribute `naked` on it.
* The libraries of the SDK are LLVM IR. The linker compiles them, together with
  the adapters in [sdk/](../sdk/), when it links.

## Link checks

The PC wraps at 25 bits, so a call near the end of flash can reach low RAM even
when the linker reports an overflow. The build therefore silences the linker with
`--dont-complain-call-overflow`, and its own [address check](../tools/relocations.py)
compares every relocated call, jump, address load and pointer with its symbol.
Branches inside a translation unit and indirect calls have no relocation to check.

## Memory layout

[image.ld](../linker/image.ld) places the program. It includes one
script for each part.

| Script | Contents |
| --- | --- |
| [ramcode.ld](../linker/ramcode.ld) | Code that reset copies to RAM |
| [data.ld](../linker/data.ld) | Initialized data, which follows it |
| [ram.ld](../linker/ram.ld) | Stacks, cleared state, DMA buffers and the heap |
| [init.ld](../linker/init.ld) | Startup tables |
| [rom.ld](../linker/rom.ld) | Entry points of the mask ROM |
| `devices.ld`, `stores.ld`, `event_hooks.ld`, `file_systems.ld`, `tws_channels.ld` | Registries |

Code and tables in flash go wherever the linker puts them. RAM is different,
because much of it is shared with something that knows the address.

| What | Why it stays in place |
| --- | --- |
| Interrupt vectors, MMU table, interrupt stack and its guards, boot handoff | BR23, its loader and mask ROM |
| Exchange memory of the radio, ACL pools, USB DMA buffers | Descriptors of the hardware hold short offsets into them |
| The rest of the state at the addresses of 3.6.0.5 | The comparisons see the same addresses and the same free heap in both images |

The state of the modules is an exception. 3.6.0.5 keeps most of it in one
struct, `controller_memory`. Here each module [has its own](../README.md#state),
and `.bss.modules` holds all of it in the memory of that struct. New state goes
there, or to `.data.private` if it has an initial value.

The serial flash driver, clock divider, P33 and power-down run from RAM while
flash cannot serve instruction fetches. The interrupt masks, context switch and
MMU routines run there too. Each source selects a `.ram_code` section for the
functions that need it, including local helpers. The [link test](../tests/test_layout.py)
checks which of them can call flash. The [flash tests](../tests/flash.py) reject any fetch outside RAM while the
controller is off.

Two gaps in the main BSS have no known owner: 12 bytes at 0x8d48, before the
[Classic exchange RAM](../bluetooth/exchange.h), and 2,048 bytes at 0xa15c,
before the ACL pools. The [SDK script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btctrler/btctler_lib_bss.ld#L6-L18)
allows a `.bredr_rxtx_bulk` input there.

The names of the sections come from the SDK. Modules register themselves in some
of them: startup functions in `.early.initcall`, file systems in
`.vfs_operations`, devices in `.device`, sleep clients in `.lp_target`, and the
record stores in `.syscfg.2.ops` to `.syscfg.0.ops`, highest priority first.

## Room for new code

The program starts at flash offset 0x30c0 and executes at 0x1e000c0. Behind it
`cfg_tool.bin` begins at 0x3841c, so the program can take 217,948 bytes. The
linker rejects a larger one. The image takes about 204,000.

The first protected range of the flash ends at 0x39000. Nothing is known to be
free between it and the records at 0x7c000. An image linked with
`--defsym=__relocate_cfg=1` takes the place of `cfg_tool.bin` too, 2,164 bytes
more. Nothing here moves the real file or updates the directory.

`make -C si check-development` links such an image with a
[sample driver](../tests/link/development.c) and a
[Bluetooth notification encoder](../tests/bluetooth/notification.c). It shows that
a module can add a startup function, a device, a sleep client, an application and
a timer without a change to the linker scripts.

## The BR23 libraries

The [BR23 SDK headers](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23)
give the names of the registers and of the mask ROM functions, which include the
memory and string functions. The SDK release that Flydigi used is unknown.

The image uses the AC63 0.4.0 release and the single-curve
[micro-ecc](https://github.com/kmackay/micro-ecc/tree/2bc81fd84556f01768f37fa60e85f2187ac00c8a)
interface. [tools/setup.sh](../../tools/setup.sh) downloads them at the versions in
[toolchain.env](../../tools/toolchain.env) and verifies each by SHA-256. For an
offline build put these files under `work/toolchain` before running Make.

| Source | Files relative to `work/toolchain` |
| --- | --- |
| AC63 BR23 | `br23/crypto_toolbox_Osize.a`, `br23/btctrler.a` |
| micro-ecc | `micro-ecc/uECC.c`, `micro-ecc/uECC.h`, `micro-ecc/LICENSE.txt` |

Keep the upstream license with any redistribution that includes the library. No SDK
archive is distributed here.

`crypto_toolbox_Osize.a` has the functions of Secure Simple Pairing and the
big integers of the Classic cipher functions, and `btctrler.a` has those
functions themselves. Its parameters are linked without the rest of `lmp.o`, which
would bring in the SDK's link manager.

The [key agreement adapter](../sdk/curve.c) uses the P-192 build of micro-ecc
with `uECC_SQUARE_FUNC=0`, as the
[AC63 0.4.0 configuration](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/crypto_toolbox/micro-ecc/uECC.h#L10-L20)
does. On bare metal micro-ecc has no source of entropy, so a
[patch](../sdk/br23-random.patch) reads the generator of the chip.

The soft floating point code comes from the toolchain's `libcompiler-rt.a`.
