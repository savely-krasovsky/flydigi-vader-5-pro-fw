# Building

The Telink images need the Telink B80 SDK and the TC32 compiler, the main MCU's image
Arm GCC, ST's peripheral library and EasyFlash, and the SI companion's image JieLi's
compiler, two libraries of the BR23 SDK and micro-ecc. The setup scripts download pinned
versions of all of them into `work/toolchain` and check their hashes. Keep the
checkout in a path without spaces.

## Linux

x86-64 only, WSL included.

```sh
sudo apt install build-essential git curl xz-utils python3-venv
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

Set `SDK_ROOT` to the directory containing `include_lib/`. Relative paths
start where Make runs, inside `si/` for `make -C si`.

```sh
make TARGET=si SDK_ROOT=/path/to/fw-AC63_BT_SDK
make TARGET=si SDK_ROOT=/path/to/earphone/sdk SDK_HEADERS_ONLY=1
```

With an unpacked [AC63 0.4.0](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354),
SI uses the original GPIO, SPI, charger, clock, initcall and HCI transport
headers, ROM map and two BR23 archives. The [adapters](../si/compat/) keep the rest of the
platform in [`si/sdk/`](../si/sdk/). For Earphone 0.2.1 and AC63
`fdc018de`, use `SDK_HEADERS_ONLY=1` to keep the installed libraries and ROM map.
A separate copy of `si/sdk/` as `SDK_ROOT` replaces the whole platform.
The checkout can then omit `si/sdk/`.

Two archives share the name `btctrler.a`. SI builds its controller and
`btstack.a` from [the reconstructed sources](../si/sdk/). The [link](../si/sdk.mk)
also takes selected routines from the AC63 controller and `crypto_toolbox_Osize.a`
in the selected SDK or `F5_TOOLS/br23/`. Controller link structures differ.
The Classic and LE sizes in bytes are 144/304 for SI, 136/300 for Earphone
0.2.1, 140/308 for Soundbox V006 and V007, and 216/388 for AC63 0.4.0.

To reuse the SI pair with the same headers and compiler, run both commands
from the checkout root. Building the image this way lets you omit
`si/sdk/btstack/` and `si/sdk/btctrler/`. Native tests still need the sources.

```sh
make -C si libs OUT=out/sdk
make TARGET=si BT_LIB_DIR=si/out/sdk/liba/br23 OUT=out/gamepad
```

For a standalone build keep `si/` and `tools/toolchain.env` together. Set
`F5_TOOLS` and `PYTHON` to the absolute paths of the installed toolchain
and venv interpreter. To try a different application, see the
[monitor](../si/tests/link/minimal/) and run
`make -C si APP=tests/link/minimal OUT=out/minimal image`.

Before changing SDKs, run `make -C si check-sdk-board SDK_ROOT=/path/to/sdk`
with the directory containing `include_lib/`. It compares SPI and charger
settings and clock callback registrations built with both sets of headers.
Check pin use separately. On this board SPI2 must drive only PB10 because
[M6 and Y use PB8 and PB9](../si/apps/gamepad/board/io.c).

For new vendor archives, update the revision and both `F5_BR23_*` hashes in
[toolchain.env](../tools/toolchain.env). Setup replaces mismatched files,
so keep the original tools for the reference build in `work/toolchain`.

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
