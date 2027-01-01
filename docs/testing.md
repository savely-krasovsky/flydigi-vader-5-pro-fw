# Testing

Most tests run functions of the linked images in
[Unicorn](https://www.unicorn-engine.org/) on the host. They need no device and no
factory files. `make venv` installs the packages, and `make help` lists the targets.

| Command | Checks |
| --- | --- |
| `make -j4 check` | All four images, and the link between the two Telink ones |
| `make check TARGET=main` | One image: `main`, `controller`, `dongle` or `si` |
| `make check TARGET=dongle T=update K=reply` | One test file of an image, and its tests by name |
| `make -j16 diff` | [Main](#against-the-factory-image) and [SI](#the-si-companion) against their factory images |
| `make -j4 lint` | clang-tidy, [Main](../main/README.md#layers) and [SI](../si/README.md#layers) layer checks, GCC's analyzer for Main |
| `make format-check` | Formatting |

`TARGET` narrows `build`, `verify`, `check`, `lint` and `diff` to one image.

GitHub Actions runs all of these for every pull request.

## The Telink images

TC32 is Telink's own instruction set, close to Thumb-1.
[tc32.py](../telink/tests/tc32.py) translates a routine to Thumb-1 and runs it with
the image's RAM and the peripheral registers as plain memory. Calls that would reach
a peripheral are intercepted and recorded or answered by the test.

The first lines of each file in [telink/tests/](../telink/tests) say what it covers.
[pytest](https://docs.pytest.org/) runs every `test_*` function of every `test_*.py`
there, each on its own emulator, so a new one needs no list. A file that tests one of
the two images skips itself on the other and says so. `test_link.py` runs the two
images against each other and waits for both: `make check` runs it last.

## The main MCU

- **`verify`** checks what the boot code and an update need from the image.
- **Emulator tests**, `main/tests/test_*.py`, find code and data by symbol and struct
  fields by the offsets that [layout.c](../main/tests/layout.c) lists. pytest runs
  them as it does the Telink ones. A test that names `fw` gets the image in an
  emulator of its own, from [conftest.py](../main/tests/conftest.py), so none depends
  on what another left behind.
- **Native tests**, `main/tests/native/test_*.c`, build code that touches no hardware
  for the host, with the address and undefined-behaviour sanitizers. The
  [Makefile](../main/Makefile) names the sources each one links. The two of the USB
  loader need Linux on x86-64, and on Windows four more are left out, which count on
  how the linker for Linux puts a stand-in in place of a function.

A native test marked `expected_failure` stands for a known defect and has to fail.
There are two, both in the USB loader: a data packet shorter than announced counts as
a whole one, and an answer carries the ID of the last report the host sent.

[test_preemption.py](../main/tests/test_preemption.py) runs an interrupt handler
before every instruction of the code that shares
[state](architecture.md#interrupts-and-shared-state) with it. `PREEMPT_FULL=1` tries
every pair of places for two interrupts, in two to three minutes.

### Against the factory image

`make diff` runs the same inputs through this image and the factory one, 7.2.2.8,
and compares frames, flash records and profiles. It builds the factory image from the
tag `main-reconstruction-v1` when it is missing. `make check` does not include it.

A difference on purpose has an entry in
[divergences.toml](../main/tests/diff/divergences.toml) that says why, and
`make diff ACCEPT=DV-<n>` records the answers under it. Any other is a bug in the
code, not in the test. With `-j` the suites run side by side, and `T=pass` runs one of
them. See [its README](../main/tests/diff/README.md).

### What a change did to the code

A change that should only move or rename code can be checked against an image built
before it, in `main/`:

```sh
make functions OLD_ELF=/path/to/before/main.elf
```

It lists the functions whose instructions differ, with addresses left out, and those
that were renamed, removed or added. It says nothing about behaviour: a function may
change and still do the same, which is what the tests are for.

## The SI companion

`make verify TARGET=si` keeps `cfg_tool.bin` at its factory offset and
[boots twice](../si/tests/nor_boot.py) on an emulated NOR chip. Only the VM and
BTIF sectors may change on first boot. A restart must issue no writes or erases.
The emulator supplies the bootloader handoff.

On Linux, `make check TARGET=si` boots the image from reset in
[the patched PI32v2 emulator](../si/tools/emulator.py) and connects Main in
Unicorn at the SPI and GPIO registers. It also runs native tests and boots
[a second application](../si/tests/link/minimal/) with the gamepad sources
absent. Use `T=minimal` to run just that boot.

`make diff TARGET=si` builds the reference from `si-reconstruction-v1` and
caches it in `work/` across changes of `OUT`. The tests compare packets,
register accesses, interrupt locks and selected RAM across both images
using [field mappings](../si/tests/factory_state.py). Try `T=arm_switch` for one
[end-to-end comparison](../si/tests/scenario/test_arm_switch.py).

The [SPI tests](../si/tests/scenario/test_spi_sampling.py) compare replies
when inputs change just before or after each image samples them. Main
waits a fixed time for the reply, and SI builds it in the interrupt of chip
select. [The bus comparison](../si/tests/diff/test_diff_bus.py) counts the
instructions up to the start of the transfer and allows a twentieth more than
the factory image takes. A task switch keeps that interrupt waiting, so
[the layout test](../si/tests/test_layout.py) requires all of its functions in
RAM. The emulator counts instructions and not time: on a controller, read
[Main's count of failed exchanges](hardware-checklist.md#si).
Also test [colour uploads](../si/tests/diff/test_diff_lighting.py) during
animation. The SPI1 interrupt can overwrite a pending SPI2 frame. The emulator
samples the DMA buffer at launch, so it cannot show which LEDs see the change.

Known differences include an extra lock so Main reads both motor levels
together, separate storage for USB callback slot 5 and the flash reference count,
and [Invalid Offset](../si/tests/test_bluetooth.py) for reads past the end of
the LE report map. Without a stored peer list, both images can mistake old
stack contents for addresses. Unused Flashplay contacts can also carry stale bytes.

Only a full `diff` writes `out/si/execution.json`. It counts factory instruction
bytes reached, including conditional instructions that may have no effect.
[The report](../si/tests/diff/execution.py) lists [reviewed gaps](../si/tests/execution_limits.py)
and code reached only by supplying a queue for the missing TWS peer.
`make lines` measures scenario coverage of the rebuilt sources. Use
`make lines D=soundbox/cpu/br23` to list missed lines in the patched drivers.
Run [`make mutations`](../si/tools/mutations.py) alone in its checkout
because it temporarily edits the sources.

## What the tests do not cover

- Interrupt timing, and how long any code takes. The main MCU's loop is measured
  [on the controller](hardware-checklist.md#time-of-a-pass).
- Range, interference and channel changes on the air.
- USB as a real host sees it, including enumeration. How the reports arrive is
  measured [from the host](hardware-checklist.md#reports-as-the-host-gets-them).
- Recovery from a failed update.
- Power consumption and stack usage.

A change that can affect these needs a controller and a receiver: at least input,
rumble, the radio link, running from the battery and repeated updates over USB. The
[hardware checklist](hardware-checklist.md) has the full list and the
[log](hardware-checklist.md#log).
