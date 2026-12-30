# Building

The Telink images need the Telink B80 SDK and the TC32 compiler, the main MCU's image
Arm GCC, ST's peripheral library and EasyFlash, and the SI companion's image JieLi's
compiler, the AC695N Soundbox SDK and micro-ecc. The setup scripts download pinned
versions of all of them into `work/toolchain` and check their hashes. Keep the
checkout in a path without spaces.

## Linux

x86-64 only, WSL included.

```sh
sudo apt install build-essential git curl xz-utils patch python3-venv
git clone https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw.git
cd flydigi-vader-5-pro-fw
tools/setup.sh
make venv
make -j4
```

`make doctor` says what is missing, and `make help` lists the targets. After changing
the SDK, the compiler or `PASS_TIMING`, build into a fresh `OUT`.

| Command | Result |
| --- | --- |
| `make -j4` | All four images |
| `make TARGET=main` | `out/main/main.bin` |
| `make TARGET=controller` | `out/controller/F5-RF-dev.bin` |
| `make TARGET=dongle` | `out/dongle/F5-Dongle-dev.bin` |
| `make TARGET=si` | `out/si/si.bin`, for the emulator only. [Do not flash it](../si/README.md) |
| `make -j4 dist` | The files of a release in `out/dist`, without the SI |

The Makefile at the top runs the ones in [main/](../main/Makefile),
[telink/](../telink/Makefile) and [si/](../si/Makefile) with the paths of the machine.
`TARGET` narrows `build`, `verify`, `check`, `lint` and `diff` to one image in the same
way.

## SI and the BR23 SDK

The [SI SDK](../si/sdk/) builds the platform and Bluetooth stack from source.
The default build takes two BR23 archives from
[AC695N Soundbox 0.0.6](https://github.com/luo-developer/hello-world/tree/210421ef34c415cb9301f5787b6ddaf01642e3cd/AC695N_soundbox_sdk_release_0.0.6/cbp_out),
`btctrler.a` and `crypto_toolbox_Ospeed.a`. The gamepad uses only selected
routines from the vendor controller alongside SI's own `btctrler.a`.

To build the gamepad without [`si/sdk/`](../si/sdk/), point `SDK_ROOT` at a
separate copy of that tree or a kit made with the same compiler. Unpack each
kit into an empty directory so old headers cannot survive an upgrade.
Relative paths start where Make runs.

```sh
make -C si sdk
kit=$(mktemp -d)
tar xzf si/out/br23-sdk.tar.gz -C "$kit"
make TARGET=si SDK_ROOT="$kit/br23-sdk"
```

Make verifies the kit against `sdk.sha256`. Rebuild it as a unit.
`liba/br23/` holds four libraries and two startup objects. Its `support.a`
depends on micro-ecc and the vendor controller in `include_lib/liba/br23/`.
SDK build tests and three native tests need the sources.

To reuse just the SI Bluetooth pair, run `make -C si libs` and set
`BT_LIB_DIR=si/out/liba/br23`. Keep `bluetooth.sha256` with the two archives.
It checks their contents and the exact public headers. Rebuild an older kit
before using it with this application.

An unpacked Soundbox `cbp_out` or [AC63 release](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354)
supplies GPIO, SPI, charger, power, clock, initcall, HCI transport and
configuration headers, the ROM map and two libraries. The [adapters](../si/compat/)
still need `si/sdk/`. Check the headers first, then try the libraries
separately. For Earphone 0.2.1 stop after the header build.

```sh
make -C si check-sdk-board check-sdk-app SDK_ROOT=/path/to/ac63
make TARGET=si SDK_ROOT=/path/to/ac63 SDK_HEADERS_ONLY=1 OUT=out/headers
make check diff TARGET=si SDK_ROOT=/path/to/ac63 OUT=out/candidate
```

CI reproduces the default `si.bin` with Soundbox 0.0.6 and with just the
headers from AC63 0.4.0 or [2.4](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/0438c86a899f830f0682e946a131798eed3343b2).
AC63 0.4.0 ships `crypto_toolbox_Osize.a` and produces a different image.
AC63 0.8.0 is the first release where the
[Classic allocation test](../si/tests/test_bluetooth.py)
observes heap use in place of SI's receive pool. For AC63 2.1 and later add
`ROM_SCRIPT=si/sdk/linker/rom.ld` to the last command. Their ROM maps omit
`sfc_suspend`, which SI still calls.

`APP_CASE=name` selects `si/apps/name/` and defaults to `gamepad`.
For a project outside `apps/`, pass its path in `APP`. Build the
[monitor](../si/tests/link/minimal/) with
`make -C si APP=tests/link/minimal OUT=out/minimal image`.

For a standalone build keep `si/` and `tools/toolchain.env` together. Set
`F5_TOOLS` and `PYTHON` to the absolute paths of the installed toolchain
and venv interpreter.

`check-sdk-app` compares the [task table](../si/apps/gamepad/app_main.c),
[idle app registration](../si/apps/gamepad/idle.c) and HCI command table.
Only the [command table](../si/sdk/btstack/commands.c) uses the SDK's
`btstack/bluetooth.h` in firmware builds when available.
The firmware keeps SI's [event layout](../si/sdk/include_lib/system/event.h).
SI, Earphone 0.2.1 and Soundbox 0.0.6 each use 20 bytes. Offsets of
`consumed`, key action and key value are 1/9/10, 1/8/9 and 2/10/11,
respectively. AC63 0.4.0 through 2.4.0 use 24 bytes and offsets 2/10/12.

Keep [gamepad record IDs](../si/apps/gamepad/include/records.h) when updating.
Earphone uses 104 for system volume and 93 for DAC trim. SI stores paired
LE devices and radio calibration there. AC63 assigns 116 to RTC trim and,
from 0.5.0, 117–127 to the BLE database. Both overlap gamepad records.

`check-sdk-board` compares SPI and charger settings, clock callback
registrations and the ADC and eFuse signatures. To run the SPI driver from
Earphone 0.2.1 (`sdk`) or Soundbox 0.0.6 (`cbp_out`), use
`make -C si check-sdk-spi-driver SDK_ROOT=/path/to/sdk`.
It enables SPI2 in a copy of `cpu/br23/spi.c`, applies the
[pin changes](../si/compat/soundbox/spi-pins.patch) with `patch` and tests a separate
emulator image. SPI2 must drive only PB10 because
[M6 and Y use PB8 and PB9](../si/apps/gamepad/board/br23/io.c).

To test the [Soundbox 0.0.6 patches](../si/compat/soundbox/series), use the
release's `cbp_out` with `cpu.a` and `system.a` alongside the two BR23 archives.
Include `image` in the same invocation so both builds use the release's
headers, ROM table and libraries.

```sh
make -j4 -C si image check-sdk-drivers diff-sdk-drivers SDK_ROOT=/path/to/cbp_out OUT=out/soundbox
```

The build checks and patches copies under `OUT/tests/soundbox`. It links the
gamepad with Soundbox startup, library version checks, crystal setup, SPI,
port wake, ADC, charge, P33, eFuse calibration, USB, logging, FreeRTOS lists
and IRQ registration.
Soundbox supplies the RF table and the settings for crystal capacitance,
transmit power, PLL timing and oscillator trim.
SI keeps its scheduler and timer cancellation. Soundbox cancels matching IDs
in both timer queues, while the SI charger must leave the ADC timer running.

Use this image in the emulator only. SI keeps the internal charger off.
Rebuild ADC clients with the patched header. SI uses eight scan slots and
VBAT channel `0x50000f`. Stock Soundbox uses ten slots and `0x5000f`.
AC63 adopted the SI channel encoding in 2.0.0 and kept ten slots.
The boot adapter uses the three-argument `clk_voltage_init` from Soundbox.
Earphone 0.2.1 and AC63 0.4.0 and 2.4 also require a fourth argument for VDC13.

To update the SDK, change the `F5_SOUNDBOX_*` and `F5_BR23_*` entries together in
[toolchain.env](../tools/toolchain.env). Use a separate directory for each
release. AC63 2.0 moved the archives from `include_lib/liba/br23` to
`cpu/br23/liba`. The [factory reference](../si/tools/reference.sh) still uses AC63
0.4.0 from `work/toolchain/br23/` or downloads it into a temporary directory.

```sh
F5_TOOLS=work/toolchain-next tools/setup.sh
make check diff TARGET=si F5_TOOLS=work/toolchain-next OUT=out/sdk-next REF_TOOLS=work/toolchain
```

## Windows

Install [Git for Windows](https://git-scm.com/download/win) first, whose shell the
Makefile uses. Then, in PowerShell:

```powershell
git clone https://github.com/savely-krasovsky/flydigi-vader-5-pro-fw.git
cd flydigi-vader-5-pro-fw
.\tools\setup.ps1
.\make.ps1 -j4
```

`setup.ps1` also installs LLVM-MinGW for GNU Make, the host compiler and clang-tidy;
`-NoHostTools` skips it. Where the documentation says `make`, use `.\make.ps1`.

The images work the same but are not the ones Linux builds byte for byte: the linker
lays out its own stubs in another order. Four things need Linux, WSL included: the SI
companion, which `make` leaves out on Windows, the factory image that `make diff` compares with is built there, as are six of Main's
native tests, which `make check` names when it leaves them out, and the release.

## Settings

Put settings of your machine into `local.mk` next to the Makefile, which git ignores.
To use tools installed elsewhere:

```make
F5_TOOLS := ../my-tools
```

`F5_TOOLS` in the environment also tells a setup script where to install. The other
variables are at the top of the [Makefile](../Makefile).

## Python for the tests

`make venv` creates `work/venv` with the test packages, the pinned clang-format and what
the build of `si/` runs. It needs Python 3.11 or later.

## Editors

`make compile-commands` writes `compile_commands.json` for the sources of all
images, which clangd and CLion read. It describes TC32 as Thumb code, so findings
about code generation do not apply to the Telink sources.
`TARGET=dongle` shows the sources in `telink/common/` as the receiver sees them.

## Releases

Try the images on the hardware first and write the run into the
[log](hardware-checklist.md#log): CI only runs the emulator. Then push a tag that
starts with `v`:

```sh
git tag -s v1.0.0 -m "v1.0.0"
git push origin v1.0.0
```

[release.yml](../.github/workflows/release.yml) tests that commit and publishes
`out/dist`. A tag with a hyphen, such as `v1.1.0-rc.1`, becomes a pre-release, which
the download links in the README skip.
