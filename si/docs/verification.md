# Verification

[SI 3.6.0.5](../README.md)

## What runs

| Goal | What it does |
| --- | --- |
| `make verify TARGET=si` | Boots the flat image from reset with a simulated ROM, flash and peripherals |
| `make check TARGET=si` | The same, the unit and [native tests](../../docs/testing.md#the-si-companion), the exchange with Main's client and the [development image](building.md#room-for-new-code) |
| `make diff TARGET=si` | Compares the image with the factory's, function by function and in whole scenarios |

[pytest](../tests/pytest.ini) runs all of them. `T=` names a file and `K=`
selects tests by name. This compares the records and nothing else:

```sh
make diff TARGET=si T=vm K=writes
```

The scenarios run Main's ARM client against both images. They include
[ten output transitions](main-link.md#wireless-startup),
[four Classic HID and reconnect sessions](main-link.md#classic-hid-and-reconnection),
[an LE profile update with live touches](flashplay.md#using-a-profile-from-main)
and cold boots of both images from the same simulated NOR. `TEST_JOBS` sets the
number of processes of each suite.

## How the comparison works

A comparison loads the factory image into one emulator and this one into
another, and gives both the same state and inputs. It then compares the
results, shared memory, register accesses, packets and calls. The harness models
I/O, flash records, task messages, reset and selected callbacks. The emulator
delivers IRQs through the PI32v2 vector table.

Tests name the code and data of the SI by symbol and field, such as
`at("controller_memory", "state.vm.next")`. [addresses.py](../tests/addresses.py)
reads the fields from the debug information of each ELF, and each emulator
finds the address in its own image. In the factory image these names come from
the ELF of the tag `si-reconstruction-v1`, whose code and data have the
addresses of the factory image. A number stands for a register, a mask ROM
function, memory that the test itself fills, or a claim about the layout.

The factory image keeps the state of most modules in one struct,
`controller_memory`, and this one in a variable for each module.
[factory_state.py](../tests/factory_state.py) maps every field of the struct to
the variable that holds it here. A comparison of the struct goes field by field,
and a pointer into it counts as equal when both point to the same field. The
bytes between the fields must stay as they were. Three fields that 3.6.0.5
writes and nothing reads are not compared, because this image leaves them out:
the address of a function that checked a mapping, a copy of the board's
Bluetooth address and the identity key of an LE pairing.

The two images have different code, so the comparison leaves out what only
follows from the compiler:

* **Pointers.** A pointer to code or to a constant counts as equal when both
  images point to the [same symbol or the same contents](../tests/pointers.py).
* **Stack.** The size of a frame, saved registers and unused bytes in a frame
  are not compared. Some records leave unused bytes of the stack in a packet
  or in flash. The tests check the bytes that the firmware assigns, and give
  both images the same bytes for the rest where these have an effect later.
* **Time.** The number of instructions is not compared. Where the arrival
  of an interrupt matters, the test [finds the last step](../tests/boundary.py)
  at which each image still reacts, and compares what happens on both sides
  of it.
* **Order of memory accesses.** Only the final contents count, unless the order
  is visible to hardware or to another task. Tests of these cases
  [watch the memory](../tests/watched_ram.py) or change it at a boundary.

A match covers the state and calls observed in those cases. It says nothing
about interrupt timing on hardware or the code behind a modelled call.

## Known differences

| What | Factory | This image | Reason |
| --- | --- | --- | --- |
| Bytes after a legacy PIN of four digits | Twelve bytes of a neighbouring table | Zeros | The declared length is four. The factory reads past its constant |
| The octet after an ATT fragment | Copied to the buffer, not sent | Not copied | It is outside the source |
| Motor levels for Main | Main's command writes both in one instruction group, which no interrupt can divide. The outputs of an Xbox host and of Flashplay write them one after the other, so that Main can get one new level and one old | Always written under an interrupt lock | The SPI interrupt must see both levels or neither, and the compiler does not promise the group |
| Unsupported wake pad, if the requested reset does not happen | Routes the low byte of the caller's R4 | Routes line 0 | The register has no defined value |
| Vendor search timeout | Six bytes of the P33 routine in an event | Six bytes of the code at the same address | The event is built from a pointer that has just been cleared |
| IDs of event listeners | Checksum of their addresses | The same, with other addresses | Only compared with each other |
| Clock limits | RAM 0x6144 | RAM 0x4fc4 | Private data starts right after the allocator state |
| Radio calibration | 49 to 52 instructions per sample | One or two more or fewer | Generated code. Not measured on hardware |
| SPI reply to Main | Inputs read about 250 instructions into the reply, ready after 660 | About 860 and 1,280 | The button scan is compiled for size. Main waits a fixed time for the reply |
| Fifth USB interface callback | Written over the reference count of the flash device | Has a slot of its own | Two objects of the factory share the word |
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

These look like faults too, but only from reading the code. No test reproduces
them, and this image keeps them:

* A read of a file copies before it limits the length, so it can run past the
  end of [the file](../storage/sdfile.c).
* An SDP reply hangs the Bluetooth task when one octet of
  [the record](../bluetooth/sdp.c) is left for the last fragment.
* A peer that does not answer the LE version request in time makes
  [the controller](../bluetooth/le_procedure.c) read a packet it does not have.
* The radio test has the longest 3-EV3 and 2-EV5 packets
  [the wrong way round](../bluetooth/radio_test.c).

## Coverage

The complete comparison writes `out/si/execution.json` with the hashes of both
images, the number of cases of each test and the bytes of factory code reached.
`mapped_bytes` is the [size of that code](../tests/factory_code.py), and
`areas` divides it by subsystem. A pair of parallel instructions has one address
in a trace, so the [decoder](../tests/trace_slots.py) adds the second one. The
unit tests, the exchange with Main and the scenarios do not count. See
[what is not reached](coverage.md).

These figures describe the emulator. They measure neither functional
completeness nor safety on hardware.

## The emulator

The test targets [stage a local copy](../tools/emulator.py) of the pinned
[pi32v2-emu](https://github.com/pskillen/pi32v2-emu) under `work/si/test-cpu`.
The JieLi assembler counts a parallel pair as one step in a conditional block.
Upstream revision `2b37a8b` counts two and executes the back edge of the flash
`memset` alignment loop even for an aligned destination. A synthetic then/else
test checks both paths and the store's use of the old register. The installed
package stays unchanged.
