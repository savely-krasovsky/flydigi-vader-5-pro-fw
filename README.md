# Flydigi Vader 5 Pro firmware

[![CI](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/actions/workflows/ci.yml/badge.svg)](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/savely-krasovsky/flydigi-vader-5-pro-fw)](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/releases/latest)

Open firmware for the four processors of the Flydigi Vader 5 Pro: the main
processor, the radio chip and the SI companion inside the controller, and the
USB receiver. It
began as a reconstruction of the factory firmware and is now developed on its
own. The project is unofficial and not affiliated with Flydigi.

## Download

| Image | Processor | This firmware | Factory firmware it is based on |
| --- | --- | --- | --- |
| [Main](main/) | MH2113, Cortex-M3 | [F5-Main.bin](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/releases/latest/download/F5-Main.bin) | [7.2.2.8](https://api-web.cdn.flydigi.com/devicefirmwares/2026/12/02/OTA_F5_MH2113_Refactor_V7228_1130.bin) |
| [Controller radio](telink/controller/) | Telink B80 | [F5-RF.bin](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/releases/latest/download/F5-RF.bin) | [1.0.4.8](https://api-web.cdn.flydigi.com/devicefirmwares/2026/12/02/OTA_F5_8208_V1048_1130.bin) |
| [USB receiver](telink/dongle/) | Telink B80 | [F5-Dongle.bin](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/releases/latest/download/F5-Dongle.bin) | [0.4.8.5](https://api-web.cdn.flydigi.com/devicefirmwares/2026/12/02/OTA_F5_Dongle_V0485_1130.bin) |
| [SI companion](si/) | JieLi AC695X | [F5-SI.bin](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/releases/latest/download/F5-SI.bin) | 3.6.0.5, in [Space Station](si/README.md#flashing) |

The links to this firmware lead to the
[latest release](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/releases/latest),
the factory ones to Flydigi's own server. The factory image of the SI comes
with Space Station only.
[Flashing](docs/flashing.md#factory-images) lists the checksums of the factory
images. This firmware still reports the factory version numbers.

[flydigi-vader-5-pro-flasher](https://github.com/savely-krasovsky/flydigi-vader-5-pro-flasher)
writes either kind of image over USB. `F5-SI.bin` goes another way than the
other three: the flasher packs it into the factory container of that chip, see
[its README](si/README.md#flashing).

**Flashing is at your own risk.** An image that starts but cannot run its own
USB update can only be replaced with a debug probe or a Telink programmer. Read
[Flashing](docs/flashing.md) first.

## Status

The images of Main, the radio chip and the receiver run on one controller and
one receiver in everyday use. The image of the SI runs on that controller too,
so far for the checks in the log only. No image has been through the whole
[hardware checklist](docs/hardware-checklist.md), and the newest commits may not
have been tried at all: its [log](docs/hardware-checklist.md#log) says which image
was, and what on it.

Not tried or not measured:

- An update that fails halfway, and the recovery with a programmer.
- Power consumption.
- Whether Main's loop keeps to its 1 ms over Bluetooth, see the
  [measured times](docs/hardware-checklist.md#time-of-a-pass).

## Build

On Linux x86-64 or WSL, in a path without spaces:

```sh
sudo apt install build-essential git curl xz-utils python3-venv
git clone https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw.git
cd flydigi-vader-5-pro-fw
tools/setup.sh
make venv
make -j4
```

The build needs no hardware and no factory files. `make help` lists the targets.
Windows builds the images but the one of the [SI companion](si/README.md)
natively as well, see [Building](docs/building.md#windows). The images of a
release are the ones CI builds on Linux.

## Changes from the factory firmware

Main:

- An update cannot write outside its flash slot, and a report that the host broke off
  or sent under a wrong ID is not carried out.
- The functions that the main loop spends most of its time in run from SRAM. On the
  cable an average pass takes 0.36 ms instead of 0.93 ms.
- It stays on when Bluetooth comes back or the cable goes in shortly after the
  link was lost. The factory firmware goes off.
- It starts when the settings area of the flash holds nothing valid. The factory
  firmware hangs there until its power is cut.
- A profile past the limits of a layer is refused whole instead of being misread.
- Writing the settings and a USB update no longer disturb each other.
- The gyroscope of the DInput report is in the accelerometer's axes, so that a
  host which reads both with one mapping, as SDL does, gets the turns right.
- A host can drive each trigger motor by a level of its own with the vibration
  command, as the factory firmware 7.1.5.4 let it. Until it does, the triggers follow
  the grips.
- A burst of motion samples that looks wrong no longer switches the gyroscope off.

[Divergences](main/tests/diff/divergences.toml) lists every answer that differs, with
the reason.

Controller radio and receiver:

- Built with Telink SDK 3.6.1; the factory images use 1.5.0.
- Radio and USB packet lengths are bounded, and an update cannot write outside its
  flash slot.
- State shared with interrupts is read and cleared with interrupts off.
- Reports that find their line or endpoint busy wait instead of being lost.
- A stop of the rumble gets through when the queue of commands is full.

The factory images can be rebuilt byte for byte from
[reconstruction-v1](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/tree/reconstruction-v1)
for the two Telink images,
[main-reconstruction-v1](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/tree/main-reconstruction-v1)
for Main and
[si-reconstruction-v1](https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw/tree/si-reconstruction-v1)
for the SI application inside the update container.

## Documentation

| Document | Contents |
| --- | --- |
| [Building](docs/building.md) | Setup, settings, releases |
| [Flashing](docs/flashing.md) | Factory images, what the device checks, recovery |
| [Architecture](docs/architecture.md) | Main loops, report paths, shared state, memory and flash |
| [Main MCU](main/README.md) | Layers and conventions of `main/` |
| [SI companion](si/README.md) | The JieLi chip: build, layers, writing the image |
| [Testing](docs/testing.md) | What the tests cover and what they cannot |
| [Hardware checklist](docs/hardware-checklist.md) | What to try by hand, measurements, the log |
| [Protocol](docs/protocol.md) | Frames, commands, radio packets, USB, the updates |
| [Contributing](CONTRIBUTING.md) | Checks before a commit, conventions |

## License

[Apache License 2.0](LICENSE). It covers this project's own contributions only
and grants no rights in the factory firmware. [NOTICE](NOTICE) says so in full
and lists the libraries the images contain.
