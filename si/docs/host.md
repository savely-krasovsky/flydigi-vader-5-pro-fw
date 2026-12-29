# Bluetooth host

[SI 3.6.0.5](../README.md)

The host is the upper half of the Bluetooth stack: connections, HID and SDP
for Classic, GATT and pairing for Low Energy. It talks to the
[controller](radio.md#controller) through HCI packets in the same chip.

| Path | Files |
| --- | --- |
| Modes, pairing, reconnection, power off | [Bluetooth task](../apps/gamepad/bt/task.c) |
| Startup commands, advertising after a disconnect | [host_init.c](../sdk/btstack/host_init.c) |
| Events and connection state | [host.c](../sdk/btstack/host.c) |
| Commands | [hci.c](../sdk/btstack/hci.c), [commands.c](../sdk/btstack/commands.c) |
| Incoming ACL packets | [host_acl.c](../sdk/btstack/host_acl.c), then [Classic](../sdk/btstack/classic_acl.c) or [LE](../sdk/btstack/le_acl.c) |

## Modes

| Mode | Use |
| ---: | --- |
| 10, 11, 12 | USB: XInput, HID, composite |
| 15 | Classic HID with a fixed clock offset |
| 18 | Switch |
| 19 | Classic, as an Xbox Wireless Controller |
| 20 | Flashplay, over LE |

Each identity has a local address of its own, which differs in the fourth octet:
`e0` alternate, `e6` primary, `e7` Xbox, `e9` Switch. The LE address is the
Classic one with 34 added to each of the last two octets.

Create Connection depends on the mode:

| Mode | Packet types | Scan repetition | Clock offset |
| ---: | --- | ---: | --- |
| 15 | `cc18` | 1 | `e433` |
| 19 | `3318` | 0 | 0 |
| Others | `3306` | 0 | 0 |

## Command formats

A descriptor holds an opcode and a format, one letter per field. The
controller has [another format language](radio.md#controller), in which some of
these letters mean something else.

| Letter | Field |
| --- | --- |
| `1` to `4`, `H` | Integer of that many bytes, connection handle. Little endian |
| `B` | Bluetooth address, sent from the last octet |
| `N` | Name, 248 bytes, padded with zeros |
| `D`, `P`, `E` | 8, 16 or 240 bytes |
| `L`, `Y` | Count for the next field. Only `Y` sends it, as one byte |
| `V`, `Z` | That many bytes |
| `X` | That many words |

`L` or `Y` has to come before `V`, `X` and `Z`. A packet has at most 256 bytes.
[Tests](../tests/diff/test_diff_hci.py)

## Queues

The [controller transport](../sdk/btctrler/transport.c) calls
[`h4_write`](../sdk/btstack/host.c) in the host. The host copies each event
into its own pool. It takes ownership of each ACL packet by pointer and
16-bit length, then gives the packet back. The connection handle tells whether it
returns to the Classic or the LE pool, so the host reads the handle before it
handles the packet.

## Classic

[Signaling](../sdk/btstack/signaling.c) opens the SDP and HID channels. The local
channel numbers start at 64. [SDP](../sdk/btstack/sdp.c) has a HID and a PnP
[record](../sdk/btstack/services.c) for modes 18 and 19 and sends them in
fragments of 64 bytes. [Tests](../tests/diff/test_diff_signaling.py)

* The legacy PIN is `0000`. The device has no input and no output for pairing.
* An outgoing RFCOMM channel can be configured, but its number is a constant
  that is zero.
* In mode 19 the host sets both motors in percent, which the SI scales to 0 to
  255 for Main.

## Low Energy

The kind of peer selects the [GATT](../sdk/btstack/gatt.c) profile: HID with an
MTU of 23, or serial with an MTU of 133. The answers are
[prebuilt](../apps/gamepad/bt/profile.c), for the exact ranges of handles that
a phone asks for. Any other range gives "not found".
[Tests](../tests/diff/test_diff_gatt.py)

The HID profile, as [a peer finds it](../tests/hid_peer.py):

| Handles | Service |
| --- | --- |
| 1–7 | GAP |
| 8–11 | GATT |
| 12–16 | Device information. 14 is Main's version, such as `7.2.2.8` |
| 17–33 | HID. 21 is the report map, 23 the touch report, 25 its CCCD |
| 34–41 | UART `6e400001-b5a3-f393-e0a9-e50e24dcca9e`. 36 takes commands, 39 sends notifications, 41 is the CCCD |
| 42–46 | `00010203-0405-0607-0809-0a0b0c0d1912` |
| 47–50 | Battery |

Quirks of the factory that a peer can see:

* The battery characteristic returns the text "Img Block" with the level in
  place of the first letter. The level is always 0 or 100.
* A Write Command is a [Flashplay command](flashplay.md#commands), whatever its
  handle.
* A write to a CCCD enables notifications, whatever its value.
* An identity address is compared with the first of the ten stored peers only.

After the subscription the host asks for an interval of 11.25 ms, a latency of
99 and a timeout of 6 s. It accepts every update that a peer asks for.

Pairing is the [legacy method](../sdk/btstack/smp.c), with
[AES in software](../sdk/btstack/aes128.c). The [AES](../cpu/br23/crypto.c) and
[CCM](../cpu/br23/ccm.c) hardware serves the controller.
[Tests](../tests/diff/test_diff_le_acl.py)

## Serial profile

A [frame](../include_lib/btstack/serial.h) is a prefix, a sequence number, an opcode, a
length and the data. The [reply](../apps/gamepad/bt/serial.c) has the opcode plus
one.

| Opcode | Command |
| ---: | --- |
| 1 | Begin an image. Stops the input reports |
| 3 | Read the product. The reply is `84` |
| 5 | Write a fragment of the image |
| 7 | Verify the image |
| 9 | Read battery and rumble profile |
| 11 | Set the rumble profile |

A fragment has 32 bytes and an 8-bit sum after them. Its sequence number gives
the place in a block of 512 bytes, and bit 7 marks the last fragment of the
image. The SI answers once per block.
[Tests](../tests/diff/test_diff_serial.py)

The [known differences and shared faults](verification.md#known-differences)
cover the bytes after a PIN, the LE handle, stored peers and the SDP fragment
that hangs the task.
