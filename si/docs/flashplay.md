# Flashplay profiles and contacts

[SI 3.6.0.5](../README.md)

In mode 20 the SI is a touch screen for a phone. A profile from the Flashplay
application says which button, stick or motion moves which finger. Main sends
raw input over SPI, and the SI does the rest.

Each input frame runs through [frame.c](../apps/gamepad/profile/frame.c): feedback,
[buttons and sticks](../apps/gamepad/profile/controls.c), [motion](../apps/gamepad/profile/motion.c),
[contacts](../apps/gamepad/profile/tick.c), [report](../apps/gamepad/profile/report.c). A frame that
finds a command from the phone handles the command and sends no input.
frame.c has the mapping and all that the mapper remembers. The other files get
pointers to what they use.

## Commands

The phone sends commands of up to 20 bytes as ATT Write Commands to the
[UART service](host.md#low-energy). Replies are notifications of handle 39.

| Short command | Effect | Reply |
| --- | --- | --- |
| `ac` mode | Bit 0 selects the direct mapping | Status |
| `ba c0` | | Status |
| `a5 01` | | Version |
| `a5 a0 00 00` | | `a5 a0`, Main's serial number (13), sum |
| `11` left right | Motor levels | None |

Values are hexadecimal. A long command has 20 bytes: command, page, block,
16 data bytes and the 8-bit sum of the first 19.

| Command | Effect |
| --- | --- |
| `40` | Turn the sticks. Page: 0 clockwise, 1 direct, 2 counterclockwise, 3 reversed |
| `41` | Output. Page: 0 touch, 1 alternating, 2 direct, 3 paused |
| `51` | Write a block of the profile |
| `52` | Clear the profile |
| `53` | Apply the profile: rebuild its index |
| `55` | Feedback: an enable byte, then three bindings of source, mode (0 press, 1 held), level, duration, motor (0 both, 1 left, 2 right) |
| `5f` | Read a block. Reply: `bb`, page + `30`, block, 16 bytes, sum |

Every long command but `5f` is acknowledged with `aa cc`, its last data byte
and its sum, even an unknown one.

| Reply | Bytes |
| --- | --- |
| Status | `ac c0 11 22 33 44 ff ff` battery `00` mode `01` output `82 69 00` major minor `fd 10` |
| Version | `a5 01`, zeros, major at 6, minor at 7, sum at 19 |

## Profile

A [mapping](../apps/gamepad/profile/mapping.h) has 900 bytes: 3 axis bindings, 15 motion
bindings, 60 button bindings and 60 sequence steps. It stays in RAM and is lost
at power off. A block has the offset `page * 128 + block * 16`.

**Writes and reads use different offsets.** An upload has some of the bindings
of each kind after the sequence steps:

| Upload offset | Contents |
| ---: | --- |
| 0 | Header, 2 axes |
| 34 | 10 motions |
| 114 | 40 buttons |
| 274 | 60 steps |
| 754 | 5 motions |
| 794 | 20 buttons |
| 874 | 1 axis |

A read returns the memory order, in which all bindings of a kind are together.
Upload offset 144, for example, is read at 193. A read beyond the profile
returns the memory that follows it.

## Reports

| Report | Handle | Contents |
| --- | ---: | --- |
| Touch | 23 | 3 contacts of 5 bytes (`id << 2`, plus 3 when down, x, y), count. x and y go from 0 to 4095 |
| Direct | 39 | Axes (4), buttons (2), triggers (2), extra buttons, system buttons, `00`, gyro X and Y (3), its origin (3), flags, `fe 00` |

Both reports stop while the radio still holds five notifications. After 601
frames with nothing to send the count starts again. The first
30 touch reports are not sent, and a changed contact is sent three times.
[Tests](../tests/scenario/test_flashplay_profiles.py)

## Contacts

At most six [contacts](../apps/gamepad/profile/track.c) are down at once. A released one
keeps its place until the release has been sent.

A binding names its source by number:

| Source | Input |
| --- | --- |
| 0–31 | Button |
| 32–43 | Chord of two buttons |
| 64–67, 68–71 | Direction of the right stick, of the left stick |
| `f0` and up | Whole stick, `f3` motion |

Two buttons are a chord if they go down within three frames. Sticks have a dead
zone of 30 and reach the end at 115. [Tests](../tests/gamepad_profiles.py)

## Using a profile from Main

[A scenario](../tests/scenario/test_arm_flashplay.py) runs Main and a phone
against the SI. It shows two things that matter to a client:

* A new binding of a chord works only after `53`.
* The SI returns feedback levels in its SPI reply, but
  [Main](../../main/display/link.c) ignores them in Flashplay mode. The grips
  stay still.

[A second one](../tests/scenario/test_flashplay_profiles.py) uploads whole
profiles with every kind of binding and plays them with buttons, sticks and
motion. It compares what the factory image and this one send to the phone and
to Main.

`make diff TARGET=si T=sweeps` compares the [stick curve](../apps/gamepad/profile/axis.c) for
all 65,536 positions.
