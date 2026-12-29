# Switch reports and commands

[SI 3.6.0.5](../README.md)

The [Switch code](../apps/gamepad/switch/) serves the cable and Bluetooth with the same
formats. A command over Bluetooth has nine bytes in front of the report. The
names of the commands follow the
[notes of dekuNukem](https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering/blob/master/bluetooth_hid_subcommands_notes.md).

[session.c](../apps/gamepad/switch/session.c) has all that the pad remembers of a console,
and the calls that the rest of the firmware makes. The other files get a
pointer to the session, and the vibration also to the last low amplitude of
each transport.

## Reports

| ID | Direction | Contents |
| --- | --- | --- |
| `30` | To the console | Buttons, sticks and motion, 49 bytes. Padded to 64 on USB |
| `31` | To the console, Bluetooth only | Report `30`, a 312-byte MCU response and its CRC-8 (polynomial `07`) |
| `3f` | To the console | Simple buttons and 16-bit sticks |
| `21` | To the console | Reply to a subcommand |
| `81` | To the console, USB only | Reply to a handshake |
| `01` | From the console | Subcommand with vibration |
| `10` | From the console | Vibration |
| `11` | From the console, Bluetooth only | MCU request |
| `80` | From the console, USB only | Handshake |

Report `30` carries the three latest motion samples, the oldest first. Main
sends gyro `(gz, gy, -gx)` and acceleration `(ay, ax, az)` in its own axes. SI
negates the second value of each, so the console gets
`(ay, -ax, az, gz, -gy, -gx)`.

The battery level in a subcommand reply uses the raw state of the charger, the
one in a periodic report the filtered state.

## Subcommands

| ID | Command | Acknowledgement and effect |
| --- | --- | --- |
| `01` | Pairing | `81`, see below |
| `02` | Device info | `82` |
| `03` | Report mode | `80` |
| `04` | Trigger times | `83` |
| `06` | Power state | `80`. Argument 0 disconnects |
| `08` | Shipment state | `80` |
| `10`, `11` | Read or write SPI flash | `90` for a read |
| `21`, `22` | MCU mode and state | `a0` for the mode |
| `30`, `38` | Player lights, Home light | `80` |
| `40` | Motion | `80`. Motion stays on for any argument |
| `48` | Vibration | `80` |
| `43` | Read motion register | No reply |

All other IDs only get an acknowledgement with the data byte 3. That includes
erasing the SPI flash and reading GPIO.

The SPI flash is emulated by [two pages in RAM](../apps/gamepad/switch/spi_page.c): factory
data at `0x6000` and user calibration at `0x8000`. Only the low two bytes of the
address count.

[Pairing](../apps/gamepad/switch/pairing.c) over the cable has four steps: the addresses, the
link key (each byte XOR `aa`, in reverse order), the confirmation, and a
reconnection. The last compares the console's address with the stored peer, and
starts over if they differ. Only the second step saves the peer. Over Bluetooth
SI always answers with step 3.

A vendor report over USB reads or writes the colours of the controller. It
starts with `55 aa`, then `a1` to read or `a0` to write, page `60` and offset
`50`.

## NFC

The [MCU emulation](../apps/gamepad/switch/mcu.c) reports version 5.24. A
[request](../apps/gamepad/switch/request.c) selects one of these operations:

| Value | Operation |
| ---: | --- |
| 0 | Initialize |
| 1 | Poll for a tag |
| 2 | Idle |
| 4 | Finish a write |
| 6 | Read |
| 8 | Write |

A tag has 540 bytes, or 135 pages of four. A read returns them in two parts of
245 and 295 bytes, with up to four page ranges in front of the first. A nonzero
selector, which counts from one, returns a single page. The
[tests](../tests/diff/test_diff_switch_report.py) use a synthetic tag. A
[scenario](../tests/scenario/test_switch_console.py) reads and writes one over Bluetooth.

The status of a write in progress, and the wait after it, need a flag that
nothing sets. No tag is ever reported as being written.

## Vibration

The console sends four bytes per motor: a high and a low band, each with a
frequency and an amplitude. SI only decides whether one of them is
[active](../apps/gamepad/switch/rumble.c). If so, it asks for full strength. See
[Motors](gamepad.md#motors) for what follows.

The [cable](../apps/gamepad/switch/rumble_usb.c) and Bluetooth have different lists of
frequencies that do not count. Both motors of a transport share the last low
amplitude, which some special values depend on. The factory does the same.
