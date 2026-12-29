# Build and memory layout

[SI 3.6.0.5](../README.md)

The [Makefile](../Makefile) compiles the shared platform sources in
`DIRS`, followed by the board and application under `APP`. The default is
`apps/gamepad`. See [building another application](sdk.md#building-another-application)
for a standalone example. The [SDK rules](../sdk/Makefile.inc) build the
Bluetooth host and controller archives and select the [vendor inputs](sdk.md).
The linker reads all members of the two local archives so the TWS channel
registrations reach the linker script. The [image builder](../tools/image.py)
flattens the ELF into `si.bin`, the raw program that the loader starts.

The [early initcalls](../linker/init.ld) follow the order of the source
directories in the Makefile. The [crystal settings](../cpu/br23/setup.c)
come first, then the [event dispatcher](../system/event_registry.c), then
[SD file system setup](../storage/sdfile.c). The [registry test](../tests/test_layout.py)
checks the linked order.

## Building SI on its own

On Linux x86-64, run these commands from the checkout root to install the
tools and build `out/si/si.bin`. The build uses GNU Make and `patch`.

```sh
tools/setup.sh
make venv
make TARGET=si
```

For a separate project, copy only `si/` and [tools/toolchain.env](../../tools/toolchain.env).
Keep `tools/` beside `si/`. You can omit `si/out/`, `si/tests/` and `si/research/`.
The build works without Git, the factory image or Main. From the new root,
set `installed` to the absolute path of the original checkout's `work/` directory.

```sh
installed=/path/to/checkout/work
make -C si libs F5_TOOLS="$installed/toolchain"
make -C si F5_TOOLS="$installed/toolchain" PYTHON="$installed/venv/bin/python"
```

The optional `libs` target builds just the Bluetooth archives in
`si/out/liba/br23/` with the JieLi toolchain. The default target builds the
archives and `si/out/si.bin`. It also needs the [BR23 libraries](#the-br23-libraries)
and Python with `pyelftools`. If `work/toolchain` and `work/venv` are in the
new root, `make -C si` finds them by default.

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
* The two AC63 archives contain LLVM IR. The linker compiles them together
  with the adapters in [sdk/](../sdk/). The local host and controller archives
  contain PI32v2 object code.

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

Ordinary variables go in `.data` or `.bss`. Adding a variable to a
[module](../README.md#state) needs no linker change. [Reset](../kernel/reset.S)
saves the loader parameters, clears BSS and copies RAM code and initialized
data from flash in one pass. The interrupt stack, both guards, the loader
parameters and the USB DMA buffers lie outside both ranges.

The linker keeps the [Classic exchange](../sdk/btctrler/exchange.h) and its ACL
pools within reach of the radio's short offsets. Between them it reserves
2,048 bytes for the space that the
[SDK script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btctrler/btctler_lib_bss.ld#L6-L18)
calls `.bredr_rxtx_bulk`. The whole group can move together.

The kernel has the same 838 low and 103 high pages of 128 bytes as in
3.6.0.5. The linker rejects static data that would take a page. The interrupt
vectors, MMU table and bootloader update area keep their hardware addresses.

The serial flash driver, clock divider, P33 and power-down run from RAM while
flash cannot serve instruction fetches. The interrupt masks, context switch and
MMU routines run there too. The source selects `.ram_code` or one of its
subsections with a [pragma](../cpu/br23/sfc.c) or an attribute such as
[`KERNEL_RAM`](../kernel/context.h). The [link test](../tests/test_layout.py)
checks which RAM functions can call flash. The [flash tests](../tests/flash.py)
reject any fetch outside RAM while the controller is off.

The names of the sections come from the SDK. Modules register themselves in some
of them: startup functions in `.early.initcall`, file systems in
`.vfs_operations`, devices in `.device`, sleep clients in `.lp_target`, and the
record stores in `.syscfg.2.ops` to `.syscfg.0.ops`, highest priority first.

## Room for new code

The program starts at flash offset 0x30c0 and executes at 0x1e000c0. Behind it
`cfg_tool.bin` begins at 0x3841c, so the program can take 217,948 bytes. The
linker rejects a larger one. The image takes about 203,000.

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

### Comparing BR23 controllers

The build selects a few routines from the vendor `btctrler.a`. To check whether
another controller could supply the rest, compare its packet headers and
link state with the sizes asserted in [bulk.h](../sdk/btctrler/bulk.h),
[lmp.h](../sdk/btctrler/lmp.h) and [le_link.h](../sdk/btctrler/le_link.h).
All sizes below are in bytes. The ID is the first 12 characters printed
by `git hash-object` for the individual `.a` file.

| Controller | Archive ID | TX / RX | LmpConnection | LeLink |
| --- | --- | ---: | ---: | ---: |
| SI 3.6.0.5 | — | 24 / 32 | 144 | 304 |
| AC63 0.4.0 | `b25653b2b6d7` | 28 / 28 | 216 | 388 |
| Soundbox V006, July 2020 | `ea3196ac8689` | 28 / 28 | 140 | 308 |
| Earphone 0.2.1, September 2020 | `dc2feb4d75c6` | 24 / 32 | 136 | 300 |
| Soundbox V006, September 2020 | `93445cdcc8a9` | 28 / 28 | 140 | 308 |
| Soundbox V007, September 2020 | `693afe80e946` | 28 / 28 | 140 | 308 |
| Soundbox V006, April 2021 | `d4b9fa49d8c9` | 28 / 28 | 140 | 308 |
| Soundbox V007, April 2021 | `d30348ece0fa` | 28 / 28 | 140 | 308 |
| Likely Earphone, April 2021 | `32ce4fe3a6bb` | 24 / 32 | 136 | 300 |

[JieLi's AC695X notes](https://doc.zh-jieli.com/KDocs/master/音频技术应用文档入口汇总/AC695N_AC696N_AC608N音箱问题整理/AC695X软件问题整理/)
list the July patch in §57, the AC460 patches in §80 and the April patches
in §145. The April archives have no version strings. The two Soundbox
versions are inferred from the code and relocations of `bt_le_next_event_time`
and `bt_le_prio_settings`, which match their named September counterparts.
Both V007 builds always return `0xffffffff` for the next event. The
[SI scheduler](../sdk/btctrler/le_scheduler.c) checks the active slots.

The July build handles [remote names](classic.md#link-manager) like SI.
Both April Soundbox builds also request a channel map and a name at link
setup. Both Earphone archives match the packet header sizes but have smaller
link structures. None of these controllers is a drop-in replacement for SI.
