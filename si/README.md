# Vader 5 Pro SI 3.6.0.5

SI is the JieLi AC695X companion (BR23, PI32v2). Main sends controller
samples over SPI. SI reads the local buttons, renders the LEDs and
handles USB, Bluetooth, Flashplay and motor feedback.

The sources rebuild the SI 3.6.0.5 application. In an emulator the image
[behaves like the factory's](docs/verification.md). It has never run on a
controller, and there is no update container or tested recovery for it.
**Do not flash it.**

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
`si/out`. The [standalone build](docs/building.md#building-si-on-its-own)
needs only the SI tree, the toolchain settings and the installed tools.
Use `make -C si libs` to build just the two Bluetooth libraries. A
[separate application build](docs/sdk.md#reusing-the-si-bluetooth-libraries)
can use these archives through `BT_LIB_DIR`.

Nothing of Flydigi's is downloaded. The sources of the tag
`si-reconstruction-v1` reproduce the factory application byte for byte, and
[reference.sh](tools/reference.sh) builds it from them. That tag also keeps
the experiments that led there, in `si/research/`. The same application is in `app/firmware/bin/controller/f5/5.0/si_chip_V3605.ufw` of
Space Station 4.2.2.3.

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| UFW | 355104 | `4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53` |
| Application | 217948 | `a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c` |

## Layers

Each module includes its own headers and those of lower layers.
The kernel, BR23 code and driver interfaces can also include one another.
Within the gamepad application, board code can load the user settings but
cannot depend on the tasks that run after startup.

| Layer | Directories | What it holds |
| --- | --- | --- |
| base | `base` `sdk` | lists, byte access, headers of the vendor libraries |
| board | `kernel` `cpu/br23` `driver` `include_lib/driver` | the RTOS and its memory, registers, clocks, flash, power |
| storage | `storage` | records in flash |
| system | `system` | application framework, events, connection state and report pacing |
| interfaces | `include_lib/btstack` `include_lib/btctrler` | public Bluetooth headers and hooks |
| transport | `usb` `sdk/btstack` `sdk/btctrler` | USB, Bluetooth host and controller |
| gamepad interfaces | `apps/gamepad/include` | button and motor interfaces, record keys and Bluetooth task messages |
| gamepad state | `apps/gamepad/state` | modes, cable, flags and paired devices |
| settings | `apps/gamepad/power` `apps/gamepad/settings` | battery readings and stored gamepad preferences |
| outputs | `apps/gamepad/feedback` `apps/gamepad/lighting` | motors and LEDs |
| USB profile | `apps/gamepad/usb` | gamepad USB interfaces, HID reports and setup requests |
| link | `apps/gamepad/link` | the SPI exchange with Main |
| input | `apps/gamepad/input` | buttons, sticks, motion and the reports made of them |
| protocol | `apps/gamepad/switch` `apps/gamepad/profile` | the Switch commands, Flashplay mappings |
| gamepad | `apps/gamepad` | board wiring, peripheral settings, applications and tasks |

**To call upwards**, the lower directory declares the function in its header
and names the layer that provides it, and a file of that layer defines it.

`make lint` checks this by the `#include` lines, with
[check-layers.py](tools/check-layers.py).

## Files

The [driver interfaces](driver/) sit alongside the device manager.
[cpu/br23](cpu/br23/) holds the chip drivers and their private headers.
The [gamepad board](apps/gamepad/board/) provides the pin assignments,
device settings and board hooks. For example, the
[charger driver](cpu/br23/charger_start.c) reads the settings that the
[board](apps/gamepad/board/devices.c) passes through the device node.
The [board compatibility test](docs/sdk.md#checking-board-settings-against-an-sdk)
checks SPI, charger and clock declarations against headers from another SDK.

The [Bluetooth task and profile](apps/gamepad/bt/) and the
[USB descriptors and reports](apps/gamepad/usb/) belong to the gamepad.
The [Bluetooth host](sdk/btstack/) and [controller](sdk/btctrler/) each build
as a static library. They publish their interfaces in [include_lib](include_lib/).
The [USB device stack](usb/) handles enumeration and class requests.

[SDK revisions](docs/sdk.md) explains how to rebuild the Bluetooth libraries,
which parts come from JieLi and how to try another release against the same
factory application.

Elsewhere a `.c` file usually has a header of the same name. A header on its
own holds types or local state. A source file can also implement a hook
declared by another module or by a vendor library.

## State

A module owns its variables, and other directories reach them through its
functions.

- Variables used by a single file are `static` in that file.
- A directory can share a private struct through a header such as
  [usb_state.h](usb/usb_state.h).
- The [gamepad state](apps/gamepad/state/) holds the active mode, peer
  history and flags shared by the application modules. The Bluetooth
  host accesses stored peers through [callbacks](include_lib/btstack/bond_store.h).
- The host and the application share [connection state](system/connection.h).
  `connection_state()` returns the struct for reading. Setters change
  individual fields. A pair of values that an interrupt must not divide
  still needs a lock.

check-layers.py checks this too.

[MODULE_STATE](base/state.h) keeps a static struct in one piece, so that the
tests find its fields.

## Source guide

| Area | Entry points and notes |
| --- | --- |
| Startup | [Reset](kernel/reset.S), [board and application](docs/startup.md), [RAM layout](linker/ram.ld) |
| RTOS | [Tasks, interrupts and memory](docs/kernel.md), [clocks and power](docs/power.md) |
| Storage | [Serial flash, VM and records](docs/storage.md) |
| Main link | [SPI interrupts](apps/gamepad/link/bus.c), [exchange](apps/gamepad/link/exchange.c), [output changes and pins](docs/main-link.md), [protocol](../docs/protocol.md#main-and-si) |
| Input | [Gamepad service](apps/gamepad/gamepad.c), [lighting and feedback](docs/gamepad.md), [Switch reports](docs/switch.md) |
| Host transports | [USB](docs/usb.md), [Bluetooth host](docs/host.md), [Flashplay mappings](docs/flashplay.md) |
| Bluetooth controller | [Radio and packet memory](docs/radio.md), [Classic](docs/classic.md), [Low Energy](docs/le.md) |
| Build and tests | [Build and memory layout](docs/building.md), [verification](docs/verification.md), [coverage](docs/coverage.md) |
