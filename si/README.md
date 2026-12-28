# Vader 5 Pro SI 3.6.0.5

SI is the JieLi AC695X companion (BR23, PI32v2). Main sends controller
samples over SPI. SI reads the local buttons, renders the LEDs and
handles USB, Bluetooth, Flashplay and motor feedback. Start at the
[ARM client](../main/display/board_client.c) and the
[SI command handler](link/command.c) for the two ends of this link.

The factory-layout build reproduces **all 217,948 bytes** of the SI
3.6.0.5 application. The independently linked build boots from reset in
the PI32v2 emulator. Both outputs are raw applications for offline work.
They have no update container, hardware validation or verified recovery
procedure. **Do not flash them.**

## Tools and reference

Run these commands at the repository root on Linux x86-64 with curl,
tar, patch, GNU Make 4.2 or newer, GCC and Python 3.11 or newer.

```sh
sh si/tools/setup.sh
make -C si venv
make -C si image check-image
make -C si IMAGE=application image check-image
```

The setup script checks the archive and the compiler for JieLi's Linux
toolchain 20260730.1. The build fetches and verifies the
[BR23 libraries and micro-ecc](docs/building.md#include-the-br23-bluetooth-libraries).
The exact SDK release used by Flydigi is unknown.

The first image uses the [factory section order](reconstruction/layout.ld)
and goes to `si/out/sdk/layout.bin`. The [independent link](reconstruction/application.ld)
produces `si/out/sdk/application.bin`. Both build directly from source
and library inputs without reference bytes or comparison maps.
The boot test runs the flat file with simulated ROM and
peripherals. The ELF supplies symbols for observations. For experiments
that need more space, see the separate [offline development image](docs/building.md#offline-development-image).

To compare against the original, first [set up Main](../main/README.md).
The reference goes in `work/si`, outside version control.

```sh
make -C si reference
make -C si practical DIFF_JOBS=4
make -C si SDK=1 regions DIFF_JOBS=4
```

Only `reference` fetches the
[factory container](https://github.com/AltMugen/flydigi-vader-5-pro-stock-firmware/releases/tag/stock-7.2.2.8).
To supply a local copy instead, pass `UFW=/path/to/si_chip_V3605.ufw`.
The original member is `app/firmware/bin/controller/f5/5.0/si_chip_V3605.ufw`
in Space Station 4.2.2.3. The script checks the container before running
[jl-misctools](https://github.com/kagaimiq/jl-misctools) and keeps just
`work/si/app.bin`. Both files belong to their respective owners. Keep them
outside version control. To skip extraction, pass `REF=/path/to/app.bin`
to `audit`, `diff`, `practical`, `match`, `regions` or `verify`.

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| UFW | 355104 | `4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53` |
| Application | 217948 | `a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c` |

## What the results mean

To reproduce the factory layout after setup, run the following from
the repository root. Only the comparison needs the reference.

```sh
make -C si SDK=1 match
```

All **1,697 of 1,697 ranges** agree in address, size and contents.
They cover 213,151 bytes. The [whole-file comparison](docs/verification.md#factory-image-identity)
also checks the other 4,797 bytes, including alignment and zero-initialized
storage. The resulting `layout.bin` has the application SHA-256 above.
The final `cmp` checks that file directly against `work/si/app.bin`.

For the [full test run](docs/verification.md#verify-both-builds), use
`make -C si verify DIFF_JOBS=4`. Both suites reach all **1,350 code
ranges**, including all 45 SDK code ranges. A range counts when the trace
reaches at least one of its instructions.

The independently linked application reaches [186,396 of 188,452 mapped
instruction bytes](research/coverage.md#standalone-application) in the
emulator (98.91%). Without the [isolated TWS queue](docs/classic.md) it
reaches 186,392 bytes, four fewer. The [execution limits](research/coverage.md#bound-for-this-configuration)
include unconditionally skipped code. These bytes stay in the denominator.

| Target | Evidence |
| --- | --- |
| `verify` | Tests both builds, checks the output files and requires execution in every code range with and without the isolated TWS queue. |
| `practical` | Tests the independent ELF and flat image, including ARM interoperation, cold boots and differential runs with ordered RAM observations. |
| `SDK=1 match` | Checks all ranges at their original addresses in `layout.elf` and every byte of its load image. |
| `SDK=1 diff` | Runs the layout build and separately linked components. The latter expose stages that the compiler inlines into the input loop. |
| `SDK=1 regions` | Maps exact and executed instruction bytes to code areas and reports gaps. |
| `audit` | Checks [AltMugen's published experiments](docs/verification.md#published-experiments) separately. |

The [XInput configuration test](docs/main-link.md#sampling-on-xinput-ticks)
requires agreement at all 27 interrupt arrival times on the first two active ticks.
During a [Flashplay profile update](docs/flashplay.md#using-a-profile-from-main),
two release notifications carry saved instruction addresses in unused
contact slots. The suite verifies their origin and reports differing bytes
separately from the active contacts.

Counts overlap. Instruction coverage counts the original instructions
reached by tests, including the second slots of parallel instructions.
Byte identity measures the linked code and data. Neither count establishes
functional equivalence outside the observed cases. See
[verification](docs/verification.md) for the scope of comparisons and
[Main and SI](docs/main-link.md) for timing diagnostics.

## Source guide

| Area | Entry points and notes |
| --- | --- |
| Startup | [Reset](system/reset.S), [board and application](docs/startup.md), [RAM layout](reconstruction/ram.h) |
| RTOS | [Tasks, interrupts and memory](docs/kernel.md), [clocks and power](docs/power.md) |
| Storage | [Serial flash, VM and records](docs/storage.md) |
| Main link | [SPI interrupts](link/bus.c), [exchange](link/exchange.c), [protocol](../docs/protocol.md#main-and-si) |
| Input | [Gamepad service](input/service.c), [lighting and feedback](docs/gamepad.md), [Switch reports](docs/switch.md) |
| Host transports | [USB](docs/usb.md), [Bluetooth host](docs/host.md), [Flashplay mappings](docs/flashplay.md) |
| Bluetooth controller | [Radio and packet memory](docs/radio.md), [Classic](docs/classic.md), [Low Energy](docs/le.md) |
| Build and research | [Linker inputs](docs/building.md), [coverage](research/coverage.md), [research inventory](research/README.md) |
