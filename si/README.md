# Vader 5 Pro SI 3.6.0.5

SI is the JieLi AC695X companion (BR23, PI32v2). Main sends controller
samples over SPI. SI reads the local buttons, renders the LEDs and
handles USB, Bluetooth, Flashplay and motor feedback. Start at the
[ARM client](../main/display/board_client.c) and the
[SI command handler](link/command.c) for the two ends of this link.

The sources rebuild the SI 3.6.0.5 application. The image has the
behaviour of the factory's, as far as the [comparison](docs/verification.md)
shows it in an emulator, and a layout of its own. It is a raw application
for offline work, without an update container or a verified recovery
procedure, and it has never run on a controller. **Do not flash it.**

## Tools and reference

The [quick start](../README.md#build) sets up this image with the others. It
builds on Linux x86-64 only. From the top of the repository:

```sh
tools/setup.sh
make venv
make TARGET=si              # out/si/si.bin
make -j8 check TARGET=si    # tests, and Main talking to the SI
make -j8 lint TARGET=si
make -j8 diff TARGET=si     # against the factory image
```

`make diff TARGET=si T=arm_switch` runs one file of the comparison, and `K=`
selects tests by name. `make` inside `si/` has the same goals and builds into
`si/out`. The image contains two [BR23 libraries and micro-ecc](docs/building.md#the-br23-libraries),
which `tools/setup.sh` downloads. The exact SDK release used by Flydigi is
unknown.

`make diff` builds the factory image to compare with from the tag
`si-reconstruction-v1`, with [reference.sh](tools/reference.sh), checks its
SHA-256 and keeps it in `work/`. Nothing of Flydigi's is downloaded. The
sources of that tag reproduce all 217,948 bytes of the factory application.
It also keeps the experiments that led there, in `si/research/`. The same
application is in `app/firmware/bin/controller/f5/5.0/si_chip_V3605.ufw` of
Space Station 4.2.2.3.

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| UFW | 355104 | `4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53` |
| Application | 217948 | `a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c` |

## What the results mean

`make diff` runs 393 comparisons of functions and 31 of whole scenarios. Each
starts the factory image and this one from the same state in two emulators and
compares what they do: results, shared memory, register accesses, packets and
calls. The comparisons of functions reach 184,768 of the 188,452 instruction
bytes of the factory image (98.05%). [Most of the rest](docs/coverage.md)
cannot run on this board, or is code that nothing calls and that this image
leaves out.

Neither count establishes that the images behave alike outside the cases
observed. Timing on hardware is unverified. The [known differences](docs/verification.md#known-differences)
are listed with their reasons.

## Layers

A directory includes itself and the layers below it, never another directory
of its own layer. The kernel and the drivers are the one exception.

| Layer | Directories | What it holds |
| --- | --- | --- |
| base | `base` `sdk` | lists, byte access, headers of the vendor libraries |
| board | `kernel` `driver` | the RTOS and its memory, registers, clocks, flash, power |
| devices | `storage` `feedback` `lighting` | records in flash, motors, LEDs |
| system | `system` | applications and events, and the state that everyone reads: mode, connection, battery, settings, pairings |
| link | `link` | the SPI exchange with Main |
| transport | `usb` `bluetooth` | the ways to a host |
| input | `input` | buttons, sticks, motion and the reports made of them |
| protocol | `switch` `profile` | the Switch commands, Flashplay mappings |
| control | `control` | the applications and the tasks that join them all, startup, power |

**To call upwards**, the lower directory declares the function in its header
and names the layer that provides it, and a file of that layer defines it.

`make lint` checks this by the `#include` lines, with
[check-layers.py](tools/check-layers.py).

## Files

A `.c` file has a header of the same name with what it offers. A header
without one holds types, or state for its own directory. A file without one
implements functions that other headers declare: the calls upwards described
above and the hooks of the vendor libraries.

## State

A module owns its variables, and other directories reach them through its
functions.

- **One file uses them**: they are `static` in that file.
- **One directory uses them**: a header such as
  [usb_state.h](usb/usb_state.h) declares the struct, and only that directory
  includes it.
- **Everyone uses them**: `system` holds them. [connection.h](system/connection.h)
  is an example: `connection_state()` returns the struct to read, and a function
  for each field changes it. The compiler knows nothing about these calls, so
  each one reads and writes the memory again, as state shared with interrupts
  needs. A pair of values that an interrupt must not divide still needs a lock.

check-layers.py fails when a directory includes a header that shows variables of
another one.

[MODULE_STATE](base/state.h) keeps a static struct in one piece, so that the
tests find its fields.

## Source guide

| Area | Entry points and notes |
| --- | --- |
| Startup | [Reset](kernel/reset.S), [board and application](docs/startup.md), [RAM layout](linker/ram.ld) |
| RTOS | [Tasks, interrupts and memory](docs/kernel.md), [clocks and power](docs/power.md) |
| Storage | [Serial flash, VM and records](docs/storage.md) |
| Main link | [SPI interrupts](link/bus.c), [exchange](link/exchange.c), [protocol](../docs/protocol.md#main-and-si) |
| Input | [Gamepad service](control/gamepad.c), [lighting and feedback](docs/gamepad.md), [Switch reports](docs/switch.md) |
| Host transports | [USB](docs/usb.md), [Bluetooth host](docs/host.md), [Flashplay mappings](docs/flashplay.md) |
| Bluetooth controller | [Radio and packet memory](docs/radio.md), [Classic](docs/classic.md), [Low Energy](docs/le.md) |
| Build and tests | [Build and memory layout](docs/building.md), [verification](docs/verification.md), [coverage](docs/coverage.md) |
