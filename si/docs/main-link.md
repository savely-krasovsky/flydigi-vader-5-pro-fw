# Main and SI over SPI

[SI 3.6.0.5](../README.md)

[The protocol](../../docs/protocol.md#main-and-si) describes the frames, the
commands and the reply. This page has the pins, the behaviour that depends on
both sides, and what the tests cover.

## Pins

| Pin | Use |
| --- | --- |
| PC2, PC3, PC4, PC5 | SPI1, slave: chip select, MOSI, clock, MISO |
| PB10 | SPI2, output to the LEDs |
| PA8, PA9 | Power code for Main. PA8 comes first. Both become low outputs at power-off |
| PA14 | A pulse of one 2 ms tick high and one low, if PA15 is low at startup. |
| PA15 | Power key, active low |
| PR0, PR1 | Trigger switches, on the RTC port |

The [board](../apps/gamepad/board/spi.c) supplies the three
[platform records](../include_lib/driver/cpu/br23/asm/spi.h) by name.
SPI0 belongs to the flash, so `spi_open` refuses it. SPI1 uses route B at
6 MHz and SPI2 uses route A at 8 MHz before the LED driver changes its
divider. The other route of SPI2 uses the USB pins.

The [chip select interrupt](../apps/gamepad/link/bus.c) starts a transfer, and SI builds the
[reply](../apps/gamepad/link/exchange.c) while Main waits a fixed time. The
[table of differences](verification.md#known-differences) has the times. The USB
interrupt has the same priority as SPI, so it runs after the reply is ready. A
change of the USB state or a vibration command that arrives in between shows in
the next reply.

## Output changes

Main sends SELECT when its output changes, and asks for pairing if it has no
saved one. For Bluetooth and Switch SI then saves the request in record 121 and
resets.

| Main's output | Group | SI mode | Main has no pairing | Main has a pairing |
| --- | ---: | ---: | --- | --- |
| Bluetooth | 2 | 19 | Reset, then become visible | Connect |
| Switch | 1 | 18 | Reset, then become visible | Search for the console |
| Flashplay | 4 | 20 | Advertise, no reset | Advertise, no reset |

The table is for an SI with an empty store. SI forgets Main's serial number at a
reset, until Main sends IDENTIFY again.

On the cable Main also uses group 1. The result depends on whether the USB host
has configured SI by then:

| Main's pairing | USB configured | SI |
| --- | --- | --- |
| Yes | Yes | Stays on the cable |
| Yes | No | Starts Bluetooth to reconnect |
| No | Yes | Stays on the cable |
| No | No | Saves a pairing request and resets |

## Tests

Two emulators, one for each processor, are joined at the SPI registers. The
exchange runs in `make check` against this image. The others run in `make diff`
against this image and the factory's.

| Test | Covers |
| --- | --- |
| [Exchange](../tests/interop.py) | All seven commands, uploads and a Flashplay session |
| [Wireless](../tests/scenario/test_arm_wireless.py) | The first table above |
| [Cable](../tests/scenario/test_arm_switch.py) | The second table, input, motion and vibration up to Main's PWM |
| [Classic](../tests/scenario/test_arm_classic.py) | A Bluetooth and a Switch session with a simulated host, and reconnection after a reset |
| [Console](../tests/scenario/test_switch_console.py) | A Switch session in which the host asks: subcommands, both flash pages, vibration, the NFC reader |
| [Console on the cable](../tests/scenario/test_switch_cable.py) | The same over USB: the handshake, pairing, the colours of the vendor's tool, and the sleep of the console |
| [Flashplay](../tests/scenario/test_arm_flashplay.py) | A mapping written and played over LE |
| [Profiles](../tests/scenario/test_flashplay_profiles.py) | Flashplay profiles with every kind of binding, played with buttons, sticks and motion |

`make diff TARGET=si T=arm_switch` runs one of these. The clocks of the
processors are not tied to each other, and there is no radio signal, encryption
or real host. When something arrives on hardware is not known from these tests.
