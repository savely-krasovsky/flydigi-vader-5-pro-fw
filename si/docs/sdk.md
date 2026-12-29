# BR23 SDK revisions

[SI 3.6.0.5](../README.md)

The tree follows the layout of JieLi's BR23 projects. The SI application,
drivers and Bluetooth libraries are reconstructions. We have no copy of
Flydigi's source tree or record of its exact SDK revision.

## Which archives go into the link

The [build](building.md) uses two files named `btctrler.a`. These are the
archive paths for `make TARGET=si` from the repository root.

| Path | Source |
| --- | --- |
| `out/si/liba/br23/btstack.a` | [SI Bluetooth host](../sdk/btstack/) |
| `out/si/liba/br23/btctrler.a` | [SI Bluetooth controller](../sdk/btctrler/) |
| `work/toolchain/br23/btctrler.a` and `work/toolchain/br23/crypto_toolbox_Osize.a` | Selected routines from [AC63 0.4.0](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/liba/br23) |

The [host](../include_lib/btstack/) and [controller](../include_lib/btctrler/)
publish their headers under `si/include_lib/`. Private headers stay beside
the C in `si/sdk/`. To build just these two archives, run
`make -C si libs`. Its default output is `si/out/liba/br23/`.

The [link](../Makefile) uses `--whole-archive` for the two local archives
so that even objects with no exported functions can register TWS channels.
`--gc-sections` then drops unused sections. Keep the vendor archives
outside this group.

## Reusing the SI Bluetooth libraries

To build the gamepad against a separate copy of the two reconstructed
archives, run these commands from the checkout root.

```sh
make -C si libs OUT=out/sdk
make TARGET=si BT_LIB_DIR=si/out/sdk/liba/br23 OUT=out/gamepad
```

`BT_LIB_DIR` selects a read-only pair of `btstack.a` and `btctrler.a`.
Both files must exist. Use the pair built from the same SI revision and
toolchain as the public headers. The AC63 distribution has a different
interface. Its two vendor inputs in `F5_TOOLS` remain separate.

The second build can omit `si/sdk/btstack/` and `si/sdk/btctrler/`. Keep
`si/include_lib/`, the common platform sources and the files directly
under `si/sdk/`. A relative directory starts at the root for `make` and
under `si/` for `make -C si`. Switching directories relinks both the
regular and development images even when the new archives are older.
Omit `BT_LIB_DIR` to build the libraries from source again.

## Building another application

The [SI makefile](../Makefile) compiles the sources in `APP` and its
immediate subdirectories. The default is [apps/gamepad](../apps/gamepad/).
Use a separate output directory to keep both images. The small monitor
in `tests/link/minimal` shows the entry points for a second application.

| Interface | Gamepad implementation |
| --- | --- |
| [Early boot](../driver/boot.h) and [board setup](../system/init.h) | [board.c](../apps/gamepad/board/board.c) |
| [Crystal and system frequency](../driver/clock.h) | [power.c](../apps/gamepad/board/power.c) |
| [Charger events](../driver/charger.h) | [app_charge.c](../apps/gamepad/app_charge.c) |
| [Task names, priorities, stacks and queues](../kernel/task_config.h) | [tasks.c](../apps/gamepad/tasks.c) |
| [Application entry point](../system/apps.h) | [app_main.c](../apps/gamepad/app_main.c) |

From the checkout root, build the monitor and run its isolated test.

```sh
make -C si APP=tests/link/minimal OUT=out/minimal image
make -C si check-minimal
```

The [monitor](../tests/link/minimal/main.c) requests 96 MHz, registers one
application and uses [three tasks](../tests/link/minimal/tasks.c). The
second command builds it in a temporary tree with no `apps/` directory.
The [boot test](../tests/image/test_minimal.py) runs the flat binary in
the emulator with a [BR23 SDFILE volume](../tests/sd_boot.py). It checks
flash detection, application registration, the clock reading and the
transition to idle. Run it with `make check TARGET=si T=minimal` or as
part of `make check TARGET=si`.

The monitor uses the same bootloader interface, flash layout and BR23
libraries. Adding a USB device or Bluetooth profile also requires the
corresponding [USB](usb.md) or [host](host.md) callbacks. The gamepad
implements these under [usb/](../apps/gamepad/usb/) and [bt/](../apps/gamepad/bt/).

## What the releases tell us

JieLi's [BR23 HID project](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/apps/hid/board/br23/Makefile#L3-L7)
links the host and controller separately. The privately supplied
`AC695N_earphone_sdk_release_0.2.1` does the same. In that distribution,
`sdk/AC695X_earphone.cbp` lists the two archives on lines 101–102 and
compiles the application and BR23 drivers from C. The board version in
`sdk/apps/earphone/board/br23/sdk_version.z.S` reads
`AC695N-V000-@20200910-$256b030`.

Earphone supplies the Bluetooth libraries as LLVM bitcode, with 44 members
in `btstack.a` and 85 in `btctrler.a`. Its application and driver sources
do not include the C for those libraries. Rebuilding them here uses the
SI sources in [sdk](../sdk/).

The Earphone controller (`git hash-object` prefix `dc2feb4d75c6`) has the
same 24-byte TX and 32-byte RX headers as SI. Its LMP connection and LE
link take 136 and 300 bytes, respectively. SI needs 144 and 304.
Check [the controller layouts](building.md#comparing-br23-controllers)
before using any other release.

The [project license](../../LICENSE) covers the authors' contributions.
The public AC63 repository carries an [Apache 2.0 license](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/LICENSE).
Check the terms and notices of each component before redistributing it.
The private Earphone package served only for comparison.

## Checking board settings against an SDK

Run this check from a checkout with `si/tests/`. Give `SDK_ROOT` the
absolute path to an unpacked SDK that contains `include_lib/`. In Earphone
0.2.1 this is the `sdk/` subdirectory. In the public AC63 tree it is the
root of the checkout.

```sh
make -C si check-sdk-board SDK_ROOT=/path/to/sdk
```

The test compiles each file with the PI32v2 compiler, first with the
[local declarations](../include_lib/driver/cpu/br23/asm/) and then with
the candidate headers. It checks three things.

* The [field types, offsets, sizes and alignment](../tests/sdk/board.c)
  must match, even if a wider field would fit in padding. The regular
  `make check TARGET=si` also checks the local definitions and tries
  [incompatible headers](../tools/test_sdk_build.py) in a temporary copy.
* The [SPI](../apps/gamepad/board/spi.c) and [charger](../apps/gamepad/board/charge.c)
  settings must produce identical object files, including the numeric values
  the SDK assigns to the board options.
* [Registering two clock callbacks](../tests/sdk/clock.c) must produce the
  same section and the same relocations in the same order.

Only headers come from the candidate SDK. Earphone 0.2.1 and AC63
[0.4.0](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354)
and [fdc018de](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/fdc018de81629e21e594d677cf05f87d288be0f0)
pass these checks.

Check each driver's behaviour separately. SI uses only PB10 on SPI2
route A, while the Earphone driver also configures PB8 and PB9. The
[bus comparison](../tests/diff/test_diff_bus.py) checks pin selection and
register accesses against the factory application.

## Trying a new revision

On Linux x86-64, start from the repository root with the
`si-reconstruction-v1` tag present.

```sh
tools/setup.sh
make venv
make diff TARGET=si
```

If the reference is missing, [reference.sh](../tools/reference.sh) builds
the tag, checks the factory application hash and saves the ELF and binary
in `work/`. Keep the original tools in `work/toolchain`.

In [toolchain.env](../../tools/toolchain.env), set `F5_BR23_URL` to the
new BR23 library directory using the full AC63 commit ID. Run
`sha256sum` on the two candidate archives and update
`F5_BR23_CONTROLLER_SHA256` and `F5_BR23_TOOLBOX_SHA256`. Keep the
compiler fixed. Use a fresh `OUT` and a separate `F5_TOOLS` for each
candidate so you can compare the two builds. [Setup](../../tools/setup.sh)
replaces files whose hashes differ. If you reuse an output directory,
changing the `F5_TOOLS` or `PI32_CLANG` path also rebuilds the objects and
the two local archives, even if the new kit has older files.

```sh
F5_TOOLS=work/toolchain-next tools/setup.sh
make doctor F5_TOOLS=work/toolchain-next
make TARGET=si F5_TOOLS=work/toolchain-next OUT=out/sdk-next
make check TARGET=si F5_TOOLS=work/toolchain-next OUT=out/sdk-next
make diff TARGET=si F5_TOOLS=work/toolchain-next OUT=out/sdk-next REF_TOOLS=work/toolchain
```

Inspect `out/sdk-next/si/si.map` for changes in archive membership and
RAM use. [The layout tests](../tests/test_layout.py) check the startup
registries and calls from RAM. [The comparisons](verification.md) check
register accesses, packets and application behaviour against the reference.

## Checking a clean build of the tag

`REF_TOOLS` defaults to `F5_TOOLS`. A relative `REF_TOOLS` starts at the
checkout root. The tag selects its compiler (20260730.1) from that
directory. For an offline reference build, point `REF_TOOLS` at the
original installation as in the example above.

The [tag's SDK rules](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/blob/si-reconstruction-v1/si/sdk/Makefile.inc)
pin the two BR23 archives and three micro-ecc files independently of
the current build. The script copies local files with matching SHA-256
hashes into a temporary directory. The tag downloads any missing or
different files there and checks all five hashes. Neither installation
changes.

Even with a fresh `OUT`, `make diff` can reuse the reference in `work/`.
[CI](../../.github/workflows/ci.yml) caches it by tag. Before adopting a
revision, test the reference build directly.

```sh
REF_TOOLS=work/toolchain-next sh si/tools/reference.sh out/sdk-next/reference.bin
```
