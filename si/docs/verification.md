# Verification

[SI 3.6.0.5](../README.md)

## What runs

| Goal | What it does |
| --- | --- |
| `make verify TARGET=si` | Boots the flat image from reset with a simulated ROM, flash and peripherals |
| `make check TARGET=si` | The same, the unit and [native tests](../../docs/testing.md#the-si-companion), the exchange with Main's client and the [development image](building.md#room-for-new-code) |
| `make diff TARGET=si` | Compares the image with the factory's, function by function and in whole scenarios |
| `make lines` | Says which lines of the sources the scenarios execute in this image |
| `make mutations` | Tries whether the comparisons notice a change to the sources |

The scenarios run Main's ARM client against both images: output changes,
Bluetooth sessions and cold boots. `TEST_JOBS` sets the number of processes of
each suite. For `T=` and `K=` see the [README](../README.md#tools-and-reference).

## How the comparison works

Two emulators start the factory image and this one from the same state. The
test then compares results, shared memory, register accesses, packets and calls.
It also counts the interrupt locks taken and released: no interrupt arrives by
itself in the emulator, so a lost lock would change nothing else.

Tests name code and data by symbol and field, such as
`at("controller_memory", "state.vm.next")`, and find the address in each image
from [its debug information](../tests/addresses.py). A number stands for a
register, a mask ROM function, memory that the test fills itself, or a claim
about the layout. The factory image keeps the state of most modules in one
struct, `controller_memory`. [factory_state.py](../tests/factory_state.py) maps
its fields to the variables of this image. For other RAM objects the tests
look up the same symbol and byte offset in both images, including pointers
through the uncached alias. When a short packet overwrites part of an old
list link, each image must retain its own previously checked bytes.

The functions of [the profile](flashplay.md) and of the
[Switch code](switch.md) take their state as arguments,
which the factory functions do not. [state_arguments/](../tests/state_arguments)
names this state for each of them, in one file for each module of the
firmware. A test passes the arguments that both images take, and the emulator
puts the state in front of them for this image.
This code no longer has the instructions of the factory image.
[One scenario](../tests/scenario/test_flashplay_profiles.py) plays profiles of
every kind of binding against both images and compares the reports and the
state of the mapper after each frame.
The Switch code keeps the order of its accesses to memory, because the
comparisons of its functions change a request while it is being answered. Two
scenarios hold the dialogue of a console, over
[Bluetooth](../tests/scenario/test_switch_console.py) and over
[the cable](../tests/scenario/test_switch_cable.py), and compare the reports
and the session after each tick.

What only follows from the compiler is not compared:

* **Pointers** to code or constants are equal when both images point to the
  [same symbol or the same contents](../tests/pointers.py).
* **Stack**: the size of a frame, saved registers and unused bytes.
* **Time**: the number of instructions. Where the arrival of an interrupt
  matters, the test [finds the last step](../tests/boundary.py) at which each
  image still reacts, and compares both sides of it.
* **Order of memory accesses**, unless hardware or another task can see it. Tests
  of these cases [watch the memory](../tests/watched_ram.py).

Three fields that 3.6.0.5 writes and nothing reads are left out of this image:
the address of a function that checked a mapping, a copy of the board's
Bluetooth address and the identity key of an LE pairing.

A match covers the observed cases. It says nothing about timing on hardware, or
about code behind a modelled call.

## Known differences

| What | Factory | This image | Reason |
| --- | --- | --- | --- |
| Bytes after a legacy PIN of four digits | Twelve bytes of a neighbouring table | Zeros | The declared length is four. The factory reads past its constant |
| The octet after an ATT fragment | Copied to the buffer, not sent | Not copied | It is outside the source |
| [Read Blob](../apps/gamepad/bt/attributes.c) past the LE report map | Reads beyond the map | ATT Invalid Offset | At offset 196 the value ends and both images return an empty fragment. [The boundary test](../tests/test_bluetooth.py) also checks offsets above it |
| Motor levels for Main | Main's command writes both in one instruction group, which no interrupt can divide. The outputs of an Xbox host and of Flashplay write them one after the other, so that Main can get one new level and one old | Always written under an interrupt lock | The SPI interrupt must see both levels or neither, and the compiler does not promise the group |
| Unsupported wake pad, if the requested reset does not happen | Routes the low byte of the caller's R4 | Routes line 0 | The register has no defined value |
| Vendor search timeout | Six bytes of the P33 routine in an event | Six bytes of the code at the same address | The event is built from a pointer that has just been cleared |
| IDs of event listeners | Checksum of their addresses | The same, with other addresses | Only compared with each other |
| Radio calibration | 49 to 52 instructions per sample | One or two more or fewer | Generated code. Not measured on hardware |
| SPI reply to Main | Inputs read about 250 instructions into the reply, ready after 660 | About 860 and 1,280 | The button scan is compiled for size. Main waits a fixed time for the reply |
| [USB interface callback in slot 5](../tests/diff/test_diff_setup.py) | Written over the reference count of the flash device | Has a slot of its own | Two objects of the factory share the word |
| RC clock without averaging | Its measurement overwrites the pointer to the TWS transmit pool | Has a word of its own | The same |
| Order of the low-power checks | USB, then the USB port and the high timer | The USB port, the high timer, then USB | The order of the linker. All of them have to agree |
| Pages of a task stack | The queue sender saves ten registers | It saves four, so a waiting task can keep a page less | Its wait routine is gone, because no caller waits |
| LE handle on connection | Stored as received, then without its flags | Stored once, without its flags | Another task could see the first value |
| Peer address from the console | Bytes arrive one by one from the report | The same, through one function | A change of the report in between shows at another step |

Both images share these faults of the factory firmware:

* Without a stored record of peers, 3.6.0.5 takes leftovers of its stack for
  addresses, and can write them to flash.
* A Flashplay notification carries leftovers of the stack in unused contact
  slots, and sends them over the air.
* The record of the Switch colours ends in two bytes that the stack had, and
  they go to flash. The scenario of the cable does not compare them.

These look like faults too, but only from reading the code. No test reproduces
them, and this image keeps them. The first four let the other side of a
connection read or write memory out of bounds:

* A block of an update over [the serial profile](../apps/gamepad/bt/serial.c) is copied
  to the place that its number gives, up to 4 KiB into a buffer of 1 KiB.
* A [Flashplay command](../apps/gamepad/profile/command.c) of up to 255 bytes is copied into a
  mailbox of 100 before its length is checked.
* A console's request for [SPI flash](../apps/gamepad/switch/spi_page.c) can name up to 255
  bytes, more than the reply or the page has.
* The [LE receiver](../sdk/btctrler/le_rx.c) never compares the MIC, and an encrypted
  packet shorter than one makes the length wrap.
* A read of a file copies before it limits the length, so it can run past the
  end of [the file](../storage/sdfile.c).
* An SDP reply hangs the Bluetooth task when one octet of
  [the record](../sdk/btstack/sdp.c) is left for the last fragment.
* Several [LE control packets](le.md#control-procedures) stop the controller.
* A peer that does not answer the LE version request in time makes
  [the controller](../sdk/btctrler/le_procedure.c) read a packet it does not have.
* The radio test has the longest 3-EV3 and 2-EV5 packets
  [the wrong way round](../sdk/btctrler/radio_test.c).

## Coverage

`make diff` runs 385 comparisons of functions and 34 of whole scenarios.
Together they reach 184,760 of the 188,452 instruction bytes of the factory
image (98.04%). [Most of the rest](coverage.md) cannot run on this board, or nothing
calls it. The figures are in `out/si/execution.json`, divided by subsystem.
The unit tests and the exchange with Main do not count.

## What the scenarios see

The coverage above counts code of the factory image. Two more goals look at
the sources of this image. They are for a module whose comparisons of
functions are to give way to a scenario.

`make -j8 lines D=apps/gamepad/profile` runs every scenario, prints totals for each
top-level directory and lists the lines of `apps/gamepad/profile/` that no scenario
reached. A nested path such as `D=apps/gamepad/board` limits that list to
the board files. `T=flashplay_profiles` runs one file of the
comparisons instead, as it does for `diff`. A line counts when the image has
code for it. [lines.py](../tests/lines.py) says what that leaves out.

A line that runs is not yet a line that a test checks. `make -j8 mutations
M=changes.txt T=flashplay_profiles` takes each line of a file of changes,

```
apps/gamepad/profile/tick.c: NEAR = 200 => NEAR = 150
```

alters the source, builds the image, runs the test and puts the source back.
It prints which tests noticed each change, and `T` may name several. A change
that none notices is one that an error could make too.
[mutations.py](../tools/mutations.py) has the details. The sources and the
image in `out/` change while it runs, so nothing else can build in that
checkout until it ends.

## Refactoring a module

The code of the application is to lose its global state, as
[si/apps/gamepad/profile](../apps/gamepad/profile) has: [frame.c](../apps/gamepad/profile/frame.c) owns the state,
and the functions of the other files get pointers to what they use. Such a
module agrees with the factory image in what it does and no longer in its
instructions, so a scenario has to take over from the comparisons of
functions. Each step ends with `make diff` and `make check` passing.

1. **List the state.** The variables of the module, who reads them from
   outside (`extern` in a header, [factory_state.py](../tests/factory_state.py)),
   and the comparisons and scenarios that pass through the module.
2. **Measure the scenarios.** `make lines D=<module>`. For each line that no
   scenario reaches, decide: a scenario can reach it, a comparison of its
   function stays for it, or the board cannot reach it.
3. **Write the scenario.** It plays what is outside the module against both
   images and after each step compares the exchange and the state of the
   module, as `STATE` does in
   [test_flashplay_profiles.py](../tests/scenario/test_flashplay_profiles.py).
4. **Change the code on purpose.** `make mutations` with twenty or more
   changes to constants and conditions of the module. For each that the
   scenario misses, make the scenario stronger, keep a comparison that notices
   it, or show that the change alters nothing.
5. **Move the state.** One file owns it, and the others take pointers, `const`
   where they do not write. Readers outside get functions in place of
   `extern`. A function that a test calls gets a line in the module's file of
   [state_arguments/](../tests/state_arguments).
6. **Remove comparisons.** A comparison of a function goes only when the
   scenario reaches all of the factory code that it reached, so that
   `execution.json` loses nothing, and when no change of step 4 is noticed by
   it alone.
7. **Describe the module** on its page here, in the same commits.

## The emulator

The tests use a [patched copy](../tools/emulator.py) of the pinned
[pi32v2-emu](https://github.com/pskillen/pi32v2-emu). Upstream counts a pair of
parallel instructions as two steps of a conditional block, where the JieLi
assembler counts one, and so runs the wrong branch.
