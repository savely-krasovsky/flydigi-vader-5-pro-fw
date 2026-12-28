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
| `make TARGET=si` | `out/si/application.bin`, for the emulator only. [Do not flash it](../si/README.md) |
| `make -j4 dist` | The files of a release in `out/dist`, without the SI |

The Makefile at the top runs the ones in [main/](../main/Makefile),
[telink/](../telink/Makefile) and [si/](../si/Makefile) with the paths of the machine.
`TARGET` narrows `build`, `verify`, `check`, `lint` and `diff` to one image in the same
way.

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
