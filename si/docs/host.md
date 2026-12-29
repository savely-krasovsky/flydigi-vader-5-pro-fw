# Bluetooth host

[SI 3.6.0.5](../README.md)

The [host library](sdk.md#which-archives-go-into-the-link) exchanges HCI
packets with the [controller](radio.md#controller) on the same chip. It
maintains channels, processes ATT requests and runs the pairing protocol.
The [gamepad](../apps/gamepad/bt/) supplies the profiles, decides how to
respond to link events and stores peers.

| Path | Files |
| --- | --- |
| Modes, pairing, reconnection, power off | [Bluetooth task](../apps/gamepad/bt/task.c) |
| Scan parameters, outgoing pages and retries | [Gamepad link policy](../apps/gamepad/bt/connect.c) |
| Classic events and HID channel changes | [Link events](../apps/gamepad/bt/events.c), [HID policy](../apps/gamepad/bt/hid.c) |
| LE peers and persistent records | [Gamepad bond store](../apps/gamepad/bt/bonds.c) |
| Startup and advertising commands | [host_init.c](../sdk/btstack/host_init.c) |
| H4 packets and the host task | [host.c](../sdk/btstack/host.c) |
| Commands | [hci.c](../sdk/btstack/hci.c), [commands.c](../sdk/btstack/commands.c) |
| Incoming ACL packets | [host_acl.c](../sdk/btstack/host_acl.c), then [Classic](../sdk/btstack/classic_acl.c) or [LE](../sdk/btstack/le_acl.c) |

## Modes

| Mode | Use |
| ---: | --- |
| 10, 11, 12 | USB XInput, HID, composite |
| 15 | Classic HID with a fixed clock offset |
| 18 | Switch |
| 19 | Classic, as an Xbox Wireless Controller |
| 20 | Flashplay, over LE |

The gamepad selects the [Classic identity](../apps/gamepad/bt/identity.c).
The fourth address octet is `e0` for the alternate peer, `e6` for the primary
peer, `e7` for Xbox and `e9` for Switch. The LE address is the Classic one
with 34 added to each of the last two octets.

The mode can change during startup. The host asks the
[application](../include_lib/btstack/product.h) for the local address,
name, device class and extended inquiry response as it sends each command.
The [LE profile](../apps/gamepad/bt/profile.c) supplies the
advertising data and the fallback name for scan responses.
[Startup tests](../tests/diff/test_diff_host_init.py) compare each HCI packet
with the factory image.

Once HCI setup finishes, the [gamepad](../apps/gamepad/bt/connect.c)
chooses whether to wait for LE, enable Classic scans or page a peer. For
an incoming connection it activates the host before publishing the request.
The host activates the current transport again on return, since the
application may have installed a new one.

Create Connection uses the following parameters for each mode.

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

The [controller](radio.md#controller) calls [`h4_write`](../include_lib/btstack/hci.h).
The [host](../sdk/btstack/host.c) uses the low eight bits of the type and
the low 16 bits of the length. Its task has an eight-word receive buffer.

| H4 packet | Message to `btstack` | Packet ownership |
| --- | --- | --- |
| Event (4) | `0x400001`, no arguments | Copy to the host FIFO before waking the task |
| ACL (2) | `0x400002`, pointer and length | The host returns the original buffer after dispatch |

Save the 12-bit ACL handle before dispatch. It selects the
[release function](../include_lib/btctrler/controller_port.h) even if dispatch
changes the header. Handles below `0x50` use the Classic pool. The rest use
the LE pool. The [HCI test](../tests/diff/test_diff_hci_host.py) follows a
packet across a queue wrap and checks that the host releases it once.

In [Earphone 0.2.1](sdk.md#what-the-releases-tell-us), `hci_packet_handler`
in `btstack_task.o` posts the event itself, rounded up to whole words.
The task has a 12-word receive buffer and the sender can retry after two
ticks. SI posts once and returns zero even if the mailbox is full.
[`test_full_inbox`](../tests/diff/test_diff_host.py) checks that all 256 bytes
of an event stay in the FIFO after a failed wakeup, even when its one-byte
length prefix wraps to zero.

## Classic

[Signaling](../sdk/btstack/signaling.c) opens the SDP and HID channels. The local
channel numbers start at 64. [Signaling tests](../tests/diff/test_diff_signaling.py)

The [gamepad](../apps/gamepad/bt/sdp_database.c) supplies the HID and PnP
records for modes 18 and 19. The [SDP server](../sdk/btstack/sdp.c) asks for the
[records and sizes](../include_lib/btstack/sdp_database.h) at the start of
each transfer and sends fragments of up to 64 bytes.
The [SDP tests](../tests/diff/test_diff_sdp.py) reassemble the records and
check the product IDs and HID report widths.

* The legacy PIN is `0000`. The device has no input and no output for pairing.
* An outgoing RFCOMM channel can be configured, but its number is a constant
  that is zero.
* In mode 19 the host sets both motors in percent, which the SI scales to 0 to
  255 for Main.

## Low Energy

The [ATT server](../sdk/btstack/gatt.c) dispatches requests through
[profile hooks](../include_lib/btstack/gatt.h). The gamepad handles
[discovery](../apps/gamepad/bt/discovery.c), [reads](../apps/gamepad/bt/attributes.c)
and [writes](../apps/gamepad/bt/write.c). The kind of peer selects HID
with an MTU of 23 or serial with an MTU of 133. The answers are
[prebuilt](../apps/gamepad/bt/profile.c), for the exact ranges of handles that
a phone asks for. Any other range gives "not found".
[Tests](../tests/diff/test_diff_gatt.py)

A [peer](../tests/hid_peer.py) finds these services in the HID profile.

| Handles | Service |
| --- | --- |
| 1–7 | GAP |
| 8–11 | GATT |
| 12–16 | Device information. 14 is Main's version, such as `7.2.2.8` |
| 17–33 | HID. 21 is the report map, 23 the touch report, 25 its CCCD |
| 34–41 | UART `6e400001-b5a3-f393-e0a9-e50e24dcca9e`. 36 takes commands, 39 sends notifications, 41 is the CCCD |
| 42–46 | `00010203-0405-0607-0809-0a0b0c0d1912` |
| 47–50 | Battery |

Several quirks of the factory image are visible to a peer.

* The battery characteristic returns the text "Img Block" with the level in
  place of the first letter. The level is always 0 or 100.
* A Write Command is a [Flashplay command](flashplay.md#commands), whatever its
  handle.
* A write to a CCCD enables notifications, whatever its value.
* An identity address is compared with the first of the ten stored peers only.

After the subscription the host asks for an interval of 11.25 ms, a latency of
99 and a timeout of 6 s. It accepts every update that a peer asks for.

The host asks the [bond store](../include_lib/btstack/bond_store.h)
for one identity at a time. It samples the active address again for each
slot. The gamepad decides when to announce a known connection and how to
update its ten slots in flash. The [ACL dispatcher](../sdk/btstack/host_acl.c)
reserves 382 bytes for the record on every dispatch. An intervening ATT
request leaves this area alone. A short read overwrites only its prefix,
so the next write can include bytes from the earlier record. The
[ACL tests](../tests/diff/test_diff_le_acl.py) check both full and partial
reads.

Pairing is the [legacy method](../sdk/btstack/smp.c), with
[AES in software](../sdk/btstack/aes128.c). The [AES](../cpu/br23/crypto.c) and
[CCM](../cpu/br23/ccm.c) hardware serves the controller.

## Serial profile

A [frame](../apps/gamepad/bt/serial.h) is a prefix, a sequence number, an opcode, a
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
