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
| `make TARGET=si` | `out/si/si.bin`, which the flasher [packs and writes](../si/README.md#flashing) |
| `make -j4 dist` | The files of a release in `out/dist`, without the SI |

The Makefile at the top runs the ones in [main/](../main/Makefile),
[telink/](../telink/Makefile) and [si/](../si/Makefile) with the paths of the machine.
`TARGET` narrows `build`, `verify`, `check`, `lint` and `diff` to one image in the same
way.

## SI and the BR23 SDK

The default build applies [SI patches](../si/sdk/patches/series) to a copy of
[AC695N Soundbox 0.0.6](https://github.com/luo-developer/hello-world/tree/210421ef34c415cb9301f5787b6ddaf01642e3cd/AC695N_soundbox_sdk_release_0.0.6/cbp_out)
under `OUT/soundbox`. Set `SDK_ROOT=/path/to/cbp_out` to use your own checkout.
The build links selected code from `cpu.a`, `system.a`, `btctrler.a` and
`crypto_toolbox_Ospeed.a`. [si/sdk/](../si/sdk/) supplies the remaining platform
code, including SI's scheduler, Bluetooth stack and controller.

### Building the gamepad separately

`SDK_ROOT` also accepts a separate copy of `si/sdk/` or a binary kit made
with the same compiler. Unpack into an empty directory to avoid stale headers.
Paths are relative to the directory where Make runs.

```sh
make -C si sdk
kit=$(mktemp -d)
tar xzf si/out/br23-sdk.tar.gz -C "$kit"
make TARGET=si SDK_ROOT="$kit/br23-sdk"
```

Rebuild the kit as a unit. Make checks `sdk.sha256`. The SDK build tests
and native list and SMP tests require sources. To reuse just the SI Bluetooth
pair, run `make -C si libs` and set `BT_LIB_DIR=si/out/liba/br23`. Keep
`bluetooth.sha256` with the archives to verify their contents and public headers.
The application supplies the [HCI commands](../si/apps/dongle/hci_cmds.c)
and [H4 receiver and host task](../si/apps/dongle/btstack.c).

`APP_CASE` selects a directory in `si/apps/` and defaults to `dongle`.
Set `APP` relative to `si/` for a different path. Build the
[monitor](../si/tests/link/minimal/) with
`make -C si APP=tests/link/minimal OUT=out/minimal image`.
Keep the [library settings](../si/tests/link/minimal/log_config/lib_system_config.c)
in the application's `log_config/` directory so the SDK can read them during LTO.
Each application provides `btif_table` (`{{0, 0}}` for no Bluetooth slots)
and `const int vm_max_size_config` in bytes across both banks. Align each
bank to a flash erase unit. SI sets `config_asser = 0` to reset on corrupt
buffers and `config_driver_asser = 1` to halt on SPI and charger assertions.
For a standalone build keep `si/` alongside
`tools/toolchain.env`. `make -C si` skips the repository's `local.mk`.
Pass absolute paths in `F5_TOOLS` and `PYTHON` for custom installations.

### Trying another release

Compare the board and application first, then the headers and scheduler
separately. The last command also tries the ROM map, controller routines
and toolbox from [AC63](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354).
Skip that command for Earphone 0.2.1.
The application uses the candidate's task and OS headers. The
[kernel bindings](../si/sdk/soundbox.mk) keep the private FreeRTOS types
that match Soundbox `queue.o`. The drivers keep their ADC, USB and user timer interfaces.
VFS and VM retain their Soundbox layouts. SI checks the candidate's SDFILE
records and configuration IDs separately.

```sh
make -C si check-sdk-board check-sdk-app SDK_ROOT=/path/to/ac63
make TARGET=si SDK_ROOT=/path/to/ac63 SDK_HEADERS_ONLY=1 OUT=out/headers
make -C si check-sdk-tasks diff-sdk-tasks SDK_ROOT=/path/to/ac63
make check diff TARGET=si SDK_ROOT=/path/to/ac63 OUT=out/candidate
```

The two scheduler targets substitute only `tasks.o` or `tasks.c.o` from
`system.a` in a separate image. `check-sdk-tasks` checks RAM placement, boot
and communication with Main. `diff-sdk-tasks` compares the scheduler with
[factory SI](architecture.md#si). Soundbox 0.0.6 passes the
first target and fails the second, including on late wake.

CI reproduces the default `si.bin` with the headers from AC63 0.4.0 and
[2.4](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/0438c86a899f830f0682e946a131798eed3343b2).
AC63 0.4.0 ships `crypto_toolbox_Osize.a`, which changes the image. The
[Classic allocation test](../si/tests/test_bluetooth.py) first observes heap
use in place of SI's receive pool with 0.8.0. AC63 2.1 and later omit
`sfc_suspend` from the ROM map. Add `ROM_SCRIPT=si/sdk/linker/rom.ld` to
the last command for those releases.

### Porting the SDK

Change `F5_SOUNDBOX_*` and `F5_BR23_*` together in
[toolchain.env](../tools/toolchain.env). Rebase the [patches](../si/sdk/patches/)
and refresh the checksums for [inputs](../si/sdk/patches/SHA256SUMS) and
[patched headers](../si/sdk/patches/headers.sha256). AC63 2.0 moved the
archives from `include_lib/liba/br23` to `cpu/br23/liba`. Keep the
[factory reference](../si/tools/reference.sh) on AC63 0.4.0.

```sh
F5_TOOLS=work/toolchain-next tools/setup.sh
make check diff TARGET=si F5_TOOLS=work/toolchain-next OUT=out/sdk-next REF_TOOLS=work/toolchain
```

Preserve these SI settings across upgrades.

- **Storage.** Follow the [Dongle profile](https://github.com/luo-developer/hello-world/blob/210421ef34c415cb9301f5787b6ddaf01642e3cd/AC695N_soundbox_sdk_release_0.0.6/cbp_out/apps/app_cfg#L268-L300)
  for 16 KiB, 128 VM slots, VFS and no static file pool. Keep
  [`SDFILE_STORAGE=0`](../si/sdk/storage/sdfile.h) for 36-byte handles.
  Soundbox `sdfile_new.o` allocates 40 bytes even with the same version number.
  The [Soundbox project](https://github.com/luo-developer/hello-world/blob/210421ef34c415cb9301f5787b6ddaf01642e3cd/AC695N_soundbox_sdk_release_0.0.6/cbp_out/AC695N_soundbox.cbp#L46-L47)
  sets 64 KiB and 256 slots. Above 128 slots Soundbox reserves IDs 117–127
  for playback positions. Keep the [SI record IDs](../si/apps/dongle/include/records.h).
  SI stores [20 bytes of radio calibration](../si/sdk/btctrler/radio_trim.h)
  at key 93. Soundbox stores 20 bytes at 94 and AC63 0.4.0 stores 29 at 93.
  Soundbox and Earphone use 93 and 104 for DAC trim and volume. AC63 uses
  116 for the RTC and, since 0.5.0, 117–127 for BLE.
- **Events.** Equal sizes can hide different [field offsets](../si/sdk/include_lib/system/event.h).
  `consumed`, key action and value are at 1/9/10 in SI, 1/8/9 in Earphone
  and 2/10/11 in Soundbox. All three use 20 bytes. AC63 0.4.0 through
  2.4.0 use 24 bytes and offsets 2/10/12.
- **Charging.** Leave the internal charger off. SI cancels a charger timer
  without cancelling an ADC timer with the same ID in the other queue.
  Rebuild ADC clients for eight slots and VBAT `0x50000f`. Soundbox uses
  ten slots and `0x5000f`. AC63 2.0 adopted SI's channel encoding
  and kept ten slots.
- **Board.** Use [`br23_set_regulator_mode`](../si/sdk/cpu/br23/regulator.c) for the
  internal DC/DC converter. Soundbox `power_set_mode` drives an external GPIO.
  Soundbox takes three arguments to `clk_voltage_init`. Earphone
  0.2.1, AC63 0.4.0 and AC63 2.4 require a fourth for VDC13. Test
  the [SPI pin patch](../si/sdk/patches/spi-pins.patch) on Soundbox or Earphone
  with `make -C si check-sdk-spi-driver SDK_ROOT=/path/to/sdk`.
  SPI2 must drive only PB10 because [M6 and Y use PB8 and PB9](../si/apps/dongle/board/br23/io.c).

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
