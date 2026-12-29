# USB device

[SI 3.6.0.5](../README.md)

The [BR23 driver](../cpu/br23/usb.c) owns the controller registers and DMA
addresses. Its [PHY code](../cpu/br23/usb_phy.c) controls the pins and the
connection to the host. The [device stack](../usb/) manages endpoints, class
callbacks and buffers. The [gamepad](../apps/gamepad/usb/device.c) selects
the classes on connection and decides when a bus event requires a restart.
Its [HID profile](../apps/gamepad/usb/hid.c) registers the interfaces, supplies
the report maps and controls when to send reports.

## Modes

| Mode | Identity | Interfaces |
| ---: | --- | --- |
| 10 | `045e:028e`, XInput | Four XInput interfaces |
| 11 | `057e:2009`, Switch Pro | HID |
| 12 | `057e:2009`, Switch Pro | HID. The second one in the count has no descriptor |
| 18 | `057e:2009`, Switch Pro | HID |

The cable selects mode 18. In normal operation nothing has been seen to select
mode 10: Main has no such request, and [startup](startup.md#saved-state) does
not accept it from the saved mode. Only the one-shot record 121 would take it.

The host's first request also decides. The [setup filter](../apps/gamepad/usb/setup.c)
looks at the length of the device descriptor request:

* 64 bytes select Switch mode.
* 8 bytes reset the chip, unless it is in Switch mode already.

The [configuration descriptor](../apps/gamepad/usb/descriptor.c) advertises
350 mA in mode 12 and 500 mA in the other modes. After opening endpoint 1,
the [HID driver](../usb/hid.c) checks with the profile again. Only mode 12
assigns an IN buffer to endpoint 2, alongside the OUT buffer.

In mode 12 a request for a report descriptor of 187 bytes is a probe. It gets an
empty reply. Any other length marks the host as connected.

## Reports

The controller uses endpoint 1 IN and endpoint 2 OUT. The
[descriptors](../apps/gamepad/usb/reports.c) hold these reports:

| Format | IN | OUT |
| --- | --- | --- |
| XInput | 20 bytes, no report ID | `00 08`, then both motors at bytes 3 and 4 |
| Switch | `30`, `21`, `81` | `01`, `10`, `80`, `82` |

Switch reports have 63 bytes after the ID.
[Switch reports and commands](switch.md) describes them. SET_REPORT on the
[control endpoint](../apps/gamepad/usb/hid.c) can also set the motors (`0201` in `wValue`)
and the peer (`0313`, `03f5`).

[Incoming reports](../usb/receive.c) go to two banks. The first bank has
priority. A short packet leaves the rest of the older report in the bank, and an
empty one still counts as a report.

The task marks a bank as free with a read, a mask and a write. If a packet
arrives between them, its mark is lost and the report is skipped. The factory
has the same race.

## Requests

The filter answers before the [generic handler](../usb/request.c). It differs
from a plain USB device in these points:

* GET_STATUS gives zero for endpoint 1 IN and for endpoint 2.
* Feature requests for data endpoints stall, so a host cannot clear a halt.
* Strings 8 and 9 are `Wireless Controller`.

A resume, and a bus reset with a host connected, reset the chip.

## Mass storage

The SDK's [mass storage](../usb/scsi.c) is in the image, but the board connects
with HID only. Its worker task starts all the same. The storage path has no
medium on this board and is tested with a
[memory disk](../tests/diff/test_diff_scsi.py).

It moves data through two banks of 2 KiB. READ(10) subtracts the size of the
next batch from the residue, and WRITE(10) that of the current one. Commands
`fb`, `fc` and `fd` start the ROM's service mode.
