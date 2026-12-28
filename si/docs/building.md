# Build and memory layout

[SI 3.6.0.5](../README.md)

The [Makefile](../Makefile) compiles every C file in the directories that
`DIRS` lists and links one image, `si.elf`. The [image builder](../tools/image.py)
flattens it into `si.bin`, the raw program that the loader starts. To add a
module, put its file in one of those directories. Make tracks the list of
sources, so adding or removing one links again.

The build needs no factory image. The [test targets](../tests/Makefile.inc)
are separate, and a checkout without `si/tests/` still builds.

## Compiler options

The [BR23 HID project](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/apps/hid/board/br23/Makefile)
uses `-Oz -g` and the backend option `-pi32v2-enable-rep-memop`, which emits
hardware repeat loops for memory operations. This build does too. Each
function and object has a section of its own, and the linker drops the ones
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

A long PI32v2 jump or call has a signed 22-bit displacement in halfwords
relative to the next instruction. The PC wraps at 25 bits. A call near
the end of flash can therefore reach low RAM even when the linker reports
overflow on the linear difference. The build uses the SDK linker option
`--dont-complain-call-overflow` and retains relocation records in the ELF.

After each link the [address check](../tools/relocations.py) decodes long
calls and jumps, immediate address loads and data pointers. Each target
must equal the symbol value plus its addend. Unsupported relocations in
loadable sections and mismatched targets fail the build. Branches resolved
inside a translation unit without a relocation and indirect calls are outside
its scope. Relocation metadata stays out of the flat image.

The image builder rejects unresolved symbols, absolute imports into the flash
of the application and overlapping loads. It fills gaps with zeros.

## Memory layout

[image.ld](../reconstruction/image.ld) places the program. It includes one
script for each part.

| Script | Contents |
| --- | --- |
| [ramcode.ld](../reconstruction/ramcode.ld) | Code that reset copies to RAM |
| [data.ld](../reconstruction/data.ld) | Initialized data, which follows it |
| [ram.ld](../reconstruction/ram.ld) | Stacks, cleared state, DMA buffers and the heap |
| [init.ld](../reconstruction/init.ld) | Startup tables |
| [rom.ld](../reconstruction/rom.ld) | Entry points of the mask ROM |
| `devices.ld`, `stores.ld`, `event_hooks.ld`, `file_systems.ld`, `tws_channels.ld` | Registries |

Code and tables in flash go wherever the linker puts them. RAM is different,
because much of it is shared with something that knows the address.

| What | Why it stays in place |
| --- | --- |
| Interrupt vectors, MMU table, interrupt stack and its guards, boot handoff | BR23, its loader and mask ROM |
| Exchange memory of the radio, ACL pools, USB DMA buffers | Descriptors of the hardware hold short offsets into them |
| Scheduler lists and allocator state | The fixed layout of the BR23 kernel |
| The rest of the state at the addresses of 3.6.0.5 | The comparisons see the same addresses and the same free heap in both images |

The state of the modules is an exception. 3.6.0.5 keeps most of it in one
struct of 6,712 bytes at 0x7310, which the tests know as `controller_memory`.
Here each module [has its own](../README.md#state), and the linker puts all of
it in `.bss.modules`, in the memory of that struct. No single address is the
same. [factory_state.py](../tests/factory_state.py) says for each field of the
struct which variable holds it here, so that a test names a field once and
finds it in both images. The build stops when this state reaches the exchange
memory of the radio.

Code that runs while the flash controller cannot fetch must be in RAM:
the serial flash driver, the clock divider, P33 and power-down. The interrupt
masks, the context switch and the MMU routines are there as well. The
[flash tests](../tests/flash.py) reject any fetch outside RAM while the
controller is off. The script stops the build when RAM code reaches the first
initialized variable at `0x28de`.

New state goes to `.bss.modules`, or to `.data.private` after the allocator
state if it has an initial value. In 3.6.0.5 the gap from there to the
interrupt stack, 0x4fc4–0x6143, holds only zeros. Reset clears the first of the
two and copies the second. Each static high-priority timer moves
the [application registry](startup.md#application-task) by 16 bytes, and each
application adds 32 bytes to it.

Two gaps in the main BSS still have unknown owners. There are 12 bytes
between the end of the struct at 0x8d48 and the start of
[Classic exchange RAM](../bluetooth/exchange.h) at 0x8d54. The known
exchange fields end at 0xa15c, leaving 2,048 bytes before the ACL pools
at 0xa95c. The [SDK script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btctrler/btctler_lib_bss.ld#L6-L18)
allows a `.bredr_rxtx_bulk` input here. The available archives do not
establish what SI placed in that space. The linker keeps both start
addresses explicit. Reset clears both gaps and neither consumes flash.

The [BR23 SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23/sdk_ld.c#L373-L391)
aligns the interrupt stack and main BSS to 32 bytes. The stack sits
between two [four-word guards](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/cpu/br23/setup.c#L176-L187)
in `.stack_magic` and `.stack_magic0`. The loader handoff follows the upper
guard, keeping it intact when reset clears the BSS. The [initialized data](../reconstruction/data.ld)
follows the scheduler code. The end of that data determines how many
bytes reset copies into RAM.

The main BSS includes the allocator's free list and stack records in
[`.mem_bss`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_bss.ld#L3-L8).
The [controller script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/btctrler/btctler_lib_bss.ld#L34-L44)
groups HCI state in `.hci_controller_bss` and LE link state in `.ble_ll_bss`.
The [layout tests](../tests/test_layout.py) verify the sizes and positions
of the SI objects inside those groups, including the private event buffer.

SI keeps the four USB DMA buffers together after the BSS clear and before
the heap. The [endpoint](../usb/endpoint_config.c) and [HID](../control/usb_output.c)
modules use the SDK names
[`.usb_ep0`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/cpu/br23/sdk_ld.c#L329-L332),
[`.usb_msd_dma` and `.usb_hid_dma`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/cpu/br23/sdk_ld.c#L382-L408).
The SDK examples use overlays for some of these buffers. SI gives each
buffer its own storage. The [boot checks](../tests/boot_contract.py)
verify the four addresses and sizes within `.bss.usb_dma`.

The [SDK system script](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_text.ld#L5-L117)
collects registrations from the modules that define them. For example,
[SDFILE](../storage/sdfile.c) emits its startup function pointer in
`.early.initcall` and its filesystem operations in `.vfs_operations`.
The [startup loop](../control/startup.c) walks the bounds supplied by
[ld](../reconstruction/init.ld). The charger uses `.device`, sleep clients
use `.lp_target` and the [record backends](../reconstruction/stores.ld)
use `.syscfg.2.ops` through `.syscfg.0.ops` in descending priority.

The board of the SI adds nothing to the general, module and late initializers.

## Room for new code

In the 3.6.0.5 SDFILE directory, the application area begins at flash offset
0x3000. The program starts at offset 0x30c0 and executes at 0x1e000c0. The
0x370 bytes of `cfg_tool.bin` begin at offset 0x3841c, so the program and the
RAM copy behind it can take 217,948 bytes. The image takes 212,336 and
leaves 5,612. The linker rejects a larger one.

The first protected range of the flash ends at 0x39000. Space from there to
the VM at 0x7c000 is not assumed to be available. An image linked with
`--defsym=__relocate_cfg=1` takes the place of `cfg_tool.bin`, which would move
to the end of the protected range. This gives the program 2,164 bytes more.
The build does not move the real file, update the directory or produce a
flashable package.

`make -C si check-development` links such an image with a
[sample driver](../tests/link/development.c) and a
[Bluetooth notification encoder](../tests/bluetooth/notification.c). The
driver registers a startup function, a device, a sleep callback, an application
and a timer without a change to the linker scripts. The test executes a cold
start and a restart from the same [simulated NOR](storage.md#spi0-and-instruction-fetch).
It checks that the startup loop calls the function exactly once per boot and
that the device manager passes the driver its 2 KiB lookup table.

Selecting the sample application allocates its history from the heap.
With a 30 ms idle window, the low-power callback permits sleep until the
history contains data. Returning to `dongle` releases the buffer, restores
the original free byte count and permits sleep again. The test checks the
resulting ATT packets, both file size limits and one word beyond each.
Neither test module enters the regular image.

## The BR23 libraries

The [BR23 SDK headers](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23)
give the register and mask ROM names. The ROM addresses for copying,
comparing and clearing memory agree with the application.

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
functions themselves. The same toolbox appears in thirteen releases, so it
cannot identify the version that Flydigi used. The [SDK tests](../tests/diff/test_diff_bluetooth.py)
call each function in both images. They also check SHA-256 against Python's
hashlib at padding boundaries, HMAC-SHA-256 against
[RFC 4231, case 6](https://www.rfc-editor.org/rfc/rfc4231#section-4.7) and
the big integers against Python's.

The [key agreement adapter](../sdk/curve.c) uses the P-192 build of micro-ecc
with `uECC_SQUARE_FUNC=0`. The [AC63 0.4.0 configuration](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/crypto_toolbox/micro-ecc/uECC.h#L10-L20)
sets both options, even though its compiled toolbox supplies the newer
multi-curve interface. This source revision predates runtime curve selection.

The bare-metal fallback in that release has no entropy source.
The [BR23 port](../sdk/br23-random.patch) provides one byte per hardware read
in a build-directory copy of the C source. The downloaded file stays
unchanged. The controller's 24-byte parameter section is linked separately
from `lmp.o` to avoid pulling in the SDK's link manager. A loopback test
compares both outputs and the 24 register reads on each CPU.

The soft floating point code comes from the R3 toolchain's `libcompiler-rt.a`.
The [runtime tests](../tests/diff/test_diff_runtime.py) check it against
Python, including invalid arithmetic and conversions of very large values.
Memory and string functions are those of the mask ROM.
