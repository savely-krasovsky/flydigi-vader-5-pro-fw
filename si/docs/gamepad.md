# Input, lighting and feedback

[SI 3.6.0.5](../README.md)

## Input

The [gamepad service](../apps/gamepad/gamepad.c) runs once per tick. It takes the
latest sample from Main, updates the Home timing, the motors and the idle
counters, and sends one report for the current mode.

Main sends eight-bit sticks. SI repeats the byte to fill 16 bits and inverts Y.
The SPI interrupt can replace the sample while the task reads it, so one report
can mix two samples. The factory does the same.

Some code has no use on this board but still runs:

* The [stick filter](../apps/gamepad/input/stick.c) learns the range of local sticks. The
  board has none, and Main's values replace the result.
* In XInput mode the service builds the report nine times before it takes the
  sample.
* The [profile gesture](../apps/gamepad/input/gamepad.c) changes the vibration strength with
  a held button and stick Y. Main's button map never sets that button.

An Xbox host sees a press of Home from the second tick to the tenth, or to the
release. Main sends Home there only if its `xinput_home` setting is on and Menu
is up.

[Flashplay mappings](flashplay.md) turn the input into touches.

## Lights

The strip has ten LEDs. SI holds [22 patterns](../apps/gamepad/lighting/patterns.h). A
pattern is a 20-byte header and ten frames of ten RGB colours. Main can replace
the first one with command `31`, or send colours directly with `33`. The
[protocol](../../docs/protocol.md#main-and-si) has the header and the pulses on
the wire.

The [strip](../apps/gamepad/lighting/led.c) gets its data from SPI2 by DMA at 8 MHz. The
buffer must be word aligned. A semaphore owns it: a task takes the semaphore
before a transfer, and the DMA interrupt gives it back. Command `33` runs in an
interrupt, where it cannot wait, so it starts the transfer at once.

## Motors

SI does not drive the motors: [motor_output](../apps/gamepad/board/motors.c) is empty in
this version. [rumble.c](../apps/gamepad/feedback/rumble.c) computes two levels, and Main
reads them over SPI.

| Strength | Minimum | Maximum | Kick left | Kick right |
| --- | ---: | ---: | ---: | ---: |
| Low (96) | 25 | 128 | 178 | 153 |
| Medium (144) | 25 | 191 | 204 | 153 |
| Default (184) | 51 | 254 | 204 | 204 |
| High (224) | 76 | 255 | 255 | 204 |

A motor starts with a kick, ten ticks on the left and five on the right. Then
the level is `minimum + request * (maximum - minimum) / 255`. It stops after
three ticks without a request. A Switch request lasts 20 ticks unless the
console repeats it.

Only in [Switch mode](../apps/gamepad/link/exchange.c) do these levels go to Main, on each
full exchange. The Xbox and Flashplay outputs set Main's levels directly, and
they stay until the host changes them.

`make diff TARGET=si T=sweeps` tries all 65,536 values of each pair of bytes in
a vibration request, but not all combinations of four bytes.
