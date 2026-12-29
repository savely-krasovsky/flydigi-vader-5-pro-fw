# Radio startup and controller interfaces

[SI 3.6.0.5](../README.md)

Classic and Low Energy share one radio, its calibration and one controller
task. The [build](sdk.md#which-archives-go-into-the-link) compiles SI's
`btctrler.a` from C and links selected routines from the AC63 0.4.0 archive
of the same name. Flydigi's exact SDK release is unknown.
Nothing here has been measured on hardware.

## Synthesizer

The [PLL](../sdk/btctrler/radio_pll.c) has a 48 MHz reference and sees twice the
channel frequency. The radio uses 81 channels from 2400 to 2480 MHz. The
[bank scan](../sdk/btctrler/radio_scan.c) looks for the tuning range in which the
loop locks and falls back to bank 15.
[Tests](../tests/diff/test_diff_radio_pll.py)

The [radio defaults](../sdk/btctrler/radio_config.c) set both oscillator
capacitor codes to 4. Each code ranges from 0 to 15. Startup clears both
fields of register `0x1e1920` together and then writes `cap_l` to bits
11–14 and `cap_r` to bits 15–18. The four transmit power limits occupy
the first two bytes of [RadioConfig](../sdk/btctrler/radio_config.h).

The [April Soundbox builds](building.md#comparing-br23-controllers) show
what the next two bytes mean. In V006, two fixed power levels follow the
limits and `bt_set_osc_cap` writes at offsets 4 and 5. V007 omits those
levels and writes the capacitor codes at offsets 2 and 3, as SI does.
Both layouts feed the same bits of the analog register.

| | SI | AC63 0.4.0 |
| --- | --- | --- |
| [Configuration](../sdk/btctrler/radio_config.h) | Delay scale at offset 11, bank limits at 24 | 10 and 22 |
| [Gain controller](../sdk/btctrler/agc.c) | Sets the top divider bits to `10`, writes `f0088` | Clears them, writes `f0000` |

The [startup test](../tests/diff/test_diff_radio_pll.py) checks the 64 gain
rows and the register writes separately. The April 2021 Soundbox V007
patch for calls with two devices has the same 512 bytes of gain data as
SI. It sets the threshold, attack and release registers to `20715d14`,
`20715d55` and `20715d00`. SI writes `1872e014`, `1872e055` and `1872e000`.

## Calibration

[Startup](../sdk/btctrler/radio_start.c) reads two records from flash.

| Record | Contents |
| ---: | --- |
| 110 | Oscillator offset stored as a CRC16 and a signed word from -200 to 200 |
| 93 | DC and I/Q trim, 20 bytes with a CRC |

If record 93 is short or damaged, the radio measures the trim and stores it.

| Step | Sweep |
| --- | --- |
| [Transmit DC](../sdk/btctrler/radio_tx_dc.c) | 200 offsets for Q, then for I, twice |
| [Transmit I/Q](../sdk/btctrler/radio_tx_iq.c) | 60 amplitudes, 60 phases |
| [Receive DC](../sdk/btctrler/radio_dc.c) | Until both channels converge, at most 2,002 attempts |
| [Receive I/Q](../sdk/btctrler/radio_rx_iq.c) | 116 amplitudes, 60 phases, ten conversions each |

The time between two conversions depends on the generated code, see the
[known differences](verification.md#known-differences).
[Tests](../tests/diff/test_diff_radio_measure.py)

The vendor commands of Classic and LE [change the oscillator
offset](../sdk/btctrler/radio_config.c). With the save flag, record 110 gets the
offset from before the change.

## Packet memory

The radio and host use two allocators.

| | [kernel/buffer.c](../kernel/buffer.c) | [packet_pool.c](../sdk/btctrler/packet_pool.c) |
| --- | --- | --- |
| Used for | Classic packets, events of the host | HCI commands and events, LE packets |
| Origin | SI | `lbuf.o` and `hw_dma.o` of the library, with guard words added |
| Damage | A bad free list runs the debugger's `trigger`, a bad header resets the chip | Assertion |

A packet stays in its queue after a consumer takes it, until it is released.
Queueing it again makes it available at its old place.
[Tests](../tests/diff/test_diff_buffer.py)

## Controller

The [controller task](../sdk/btctrler/controller_task.c) starts the radio
and both link layers. Its [mailbox](../sdk/btctrler/controller_mail.c) takes
link events, HCI commands and update requests of up to 16 words. When the
mailbox fills, `controller_post_link` retries every two ticks unless the
caller is an interrupt or the controller task itself.
[Task tests](../tests/diff/test_diff_controller_task.py)

Before launching the task, `controller_launch` installs the
[H4 table](../sdk/btctrler/transport.c). Its [layout](../sdk/btctrler/transport.h)
is 40 bytes long. The callback at offset 24 sends events and ACL packets
to the host. The [transport and retry tests](../tests/diff/test_diff_hci.py)
check the linked callbacks and the controller's retry timing.

The same slot in [Earphone 0.2.1](sdk.md#what-the-releases-tell-us) points
to `h4_controller_send_packet` in `h4_controller_interface.o`. Compiling its
bitcode for PI32v2 R3 at `-Oz` gives a 14-byte adapter. It narrows the type
and length, calls `hci_packet_handler` and returns zero. SI's slot calls
`h4_write` directly. Keep the [host queue rules](host.md#queues) when
changing this interface.

The controller packs command and event fields with
[format strings](../sdk/btctrler/format.c), the library's `__vsprintf`.

| Letters | Field |
| --- | --- |
| `1` to `4` | Integer of that many bytes, little endian |
| `H` | Connection handle |
| `A` | Bluetooth address |
| `L`, `l` | Count for a block. Only `l` sends it, as one byte |
| `B` | Block with that count |
| `Cnnn`, `cnn` | Block with a fixed size |
| `bNN` | List of bytes. It resets the size, so it has to come first |

The [host](host.md#command-formats) has a different language.

The [sleep code](../sdk/btctrler/radio_sleep.c) registers one client each for
Classic and LE. After sleep it corrects the radio clock with the calibration
of the RC oscillator. [Tests](../tests/diff/test_diff_sleep.py)
