# Main and SI over SPI

[SI 3.6.0.5](../README.md)

## ARM and PI32v2 interoperation

The [link](../link/) accepts all seven requests from
[Main](../../main/display/board_client.c). See [the protocol](../../docs/protocol.md#main-and-si)
for the fields and reset path. The component tests use
[pi32v2-emu](https://github.com/pskillen/pi32v2-emu). The `check-main` target
uses the [Main build tools](../../main/README.md) and runs the linked ARM client
against `component.elf` and `layout.elf`. With `SDK=1` it also runs against
the independently linked `application.elf`. Each link starts with fresh
emulators. Both SPI drivers run against a model of GPIO and byte clocks,
including the port and DMA interrupts on SI. It covers both uploads, version,
selection, pairing, display, exchange and polling. The same test follows
the 13-byte Main serial number and the SI version from `board_version`
to two Flashplay notifications. It checks the serial bytes, reversed
version octets and both checksums before the radio send.

For `application.elf` the [scheduled exchange](../tests/interop.py) runs
twice. The first boot has a saved Flashplay request. The second starts
with erased record stores. SI formats the VM, completes calibration and
waits for Main to send IDENTIFY and SELECT. The ARM client selects group
4 with action 1 and SI starts advertising on the same scheduler. Each
run connects a simulated LE peer.

On Main, `device_init` builds a serial number from a synthetic STM32 UID.
The ARM client uses the default model because its settings store remains
uninitialized. The test follows Main's IDENTIFY request to a GATT read of version
7.2.2.8 and checks the serial and SI version notifications in both LE
transmit banks.

Main's `companion_reports_update` builds a 24-byte report from sample
controls, including both triggers and all six IMU words. The ARM client
reads the peer's two motor levels. After subscription, the SI user task
packs Main's input into a direct notification in the second LE TX bank.
The first run exchanges 320 SPI bytes across IDENTIFY, three input frames
and two read-only polls with different setup delays. SELECT adds 64 bytes
on a cold start. Neither run changes NOR during LE traffic. The model connects
chip select edges and individual SPI bytes. The clocks run independently.

The [upload test](../tests/interop.py) pauses a colour transfer after the first
24 bytes. An animation can finish while SI waits for the remaining six.
Restarting the colour transfer at chunk zero returns index `0xff` and
resets that transfer. Main stops on this reply. The next attempt sends
both chunks and drives SPI2. Empty uploads leave the bus idle. Main also
polls all four combinations of PA8 and PA9 while USB is active. PA8 takes
priority, independently of the cable state and pairing transport.

## Wireless startup

The [wireless](../tests/arm_wireless.py) and [cable](../tests/arm_switch.py)
tests in `practical` run the same ARM routines twice. First the
[register model](../tests/arm_link.py) connects them to the original SI
application. Then it uses `application.bin`. Both processors start SI
at the reset vector. The SI ELF provides symbols and a check of the
flat file contents. Main runs the output transition, mapping and polling
routines directly. The test supplies the ARM timebase ticks.

For each wireless output Main starts with either an empty pairing slot or
a saved flag. Both runs start SI with an erased record store. This tests
what happens when the saved state on Main outlives the one on SI.

| Main mode | SELECT group | SI mode | Empty Main slot | Saved Main flag |
| --- | ---: | ---: | --- | --- |
| Bluetooth | 2 | 19 | Reset, then configure scanning | Start a connection attempt |
| Switch | 1 | 18 | Reset, then enable scanning | Start a vendor search |
| Flashplay | 4 | 20 | Advertise without a reset | Advertise without a reset |

Each run covers 104 input ticks. The comparison includes the order and
contents of HCI packets, the LED frames, Main's SPI requests and replies
and the resulting NOR. The serial is blank after a reset until Main's
second IDENTIFY. No remote device answers these connection attempts.
The [Flashplay exchange](#arm-and-pi32v2-interoperation) separately
supplies a simulated peer.

After the quiet period, four of these sessions hold Home for ten samples,
release it, then press Home with Menu. In Bluetooth mode,
[Main's report builder](../../main/protocol/companion.c) forwards Home
only when the `xinput_home` setting is enabled and Menu is up. The saved
slot test loads the default settings, which enable it. The empty slot
test leaves all settings zero. Switch forwards both buttons in either case.
The test follows the SPI bits into SI's hold counter and the standard
and simple Switch reports. Neither bit appears in Xbox report 1.

## Classic HID and reconnection

The [Classic test](../tests/arm_classic.py) supplies a simulated peer after
the wireless startup sequence. Both modes start with empty stores. The
peer waits for SI to arm the inquiry and page scans. It completes the
inquiry window on IRQ 27, lets the radio slot timer switch to page scan
on IRQ 28 and sends a page, a synchronization packet and a poll. A radio
interrupt can wake the controller before the input task resumes. The test
captures HCI traffic at both boundaries.

The peer negotiates a basic link and opens HID control and interrupt
channels. It exchanges L2CAP feature and configuration packets and checks
the input reports in the transmit DMA banks. Main alternates A every
10 ms in this model. The test checks 37 Xbox reports and 24 simple Switch
reports during the input and feedback sequence.

Both output commands initially produce 204 on each grip. The Switch
levels change as the two kick timers expire, then drop to zero on the
poll following the twentieth update. The Xbox motor timers expire after
30 updates, but Main still sees 204 on both sides until an explicit stop.
[The Xbox handler](../bluetooth/classic_acl.c) writes the board levels
directly. Only [Switch exchanges](../link/exchange.c) refresh them from
the internal motor cache on each poll. The model checks both grip PWM
channels throughout the sequence.

The Xbox session then checks Home on HID report 2. A two-tick press sends
one and the release sends zero. SI queues the first status before the
regular input report in the other DMA bank. If Home stays down for ten
ticks, SI sends zero before the release and repeats zero on release.
Holding Menu on the second tick prevents a Home status report.

After a remote disconnect the controller releases its frame and handle.
The test checks VM records 126, 116, 120 and 119, including the other
three peer slots. A new SI processor starts from that NOR alone. Bluetooth
pages the saved address. Switch uses the vendor search and receives a
reply with the peer clock. The peer ends this second attempt during setup.
The test covers a simulated link without authentication or encryption.
It does not model RF timing, signal quality or interoperability with a
physical host.

## Switch over the cable

The [joint boot test](../tests/arm_switch.py) runs the linked Main with
the original SI, then repeats the session with the independent SI build.
It enters [Main's output transition](../../main/control/transitions.c)
in Switch mode with a cable present. Main selects the Switch output
(group 1), even on the cable. The test supplies the power delays and
runs SI from reset with an erased record store. The USB host can finish
configuration before or after Main's SELECT.

| Main pairing slot | USB configured at SELECT | Result on SI |
| --- | --- | --- |
| Paired | Yes | Stay on the cable |
| Paired | No | Start the Bluetooth host for reconnection |
| Empty | Yes | Stay on the cable |
| Empty | No | Save a pairing request and ask P33 to reset |

In the last case the test finishes the SPI transaction, then starts a
fresh processor with the same NOR and the cable present. The Bluetooth
task consumes record 121 and appends a cleared record before opening the
host. On a further boot with the cable removed there is no new pairing
request or NOR write. The model does not establish the physical delay
between the P33 write and loss of power.

With an empty slot Main waits 900 ms before repeating IDENTIFY. The
test drives ten Main timebase ticks and five SI timer interrupts per
input frame. In the reset case the first eleven frames of this wait
cover USB reattachment. Both processors can then exchange input.
The test supplies fourteen button presses to Main's
[default mapping](../../main/mapping/mapping.c) and follows them through
SPI to USB, including the swapped face buttons. It then sends two
vibration commands from EP2 back into Main's companion input. It compares the SPI requests
and replies, USB control and input packets, HCI and LED output, and
persistent storage. These are four event sequences with independent
processor clocks.

The two commands start the left grip and then the right. SI returns
204 for each active grip. Main's mapping converts these levels to 141
and 179. With both grips set to rumble, [the grip curves](../../main/haptics/grips.c)
produce duties of 146 and 206. The test runs [the PWM driver](../../main/driver/pwm.c)
with a simulated TIM1 period register of 255 and checks CCR1 and CCR3.
The left channel is inverted, so its compare value is 109. This checks
the path through the register writes. It does not model the motors.

The test also injects four sets of raw IMU readings on Main. Given
gyro `(gx, gy, gz)` and acceleration `(ax, ay, az)`, Main transmits
`(gz, gy, -gx, ay, ax, az)`. SI packs `(ay, -ax, az, gz, -gy, -gx)` into
each Switch history slot. At this SPI boundary the SI task has already
called [motion_push](../input/motion.c) and is entering
[gamepad_service](../input/service.c). Crossing from 127 to 128 changes
ZL or ZR in the current USB report. The matching motion reading appears
in the next report. All three history slots are checked until the last
sample leaves the report.

## Buttons and bus routing

[Board startup](../driver/board_io.c) reads PA15 after the
[button setup](../driver/buttons.c). A low level drives PA14 high and low
for one Timer 1 tick each. Both paths release PA14 as a digital input with
the pulls off. The button driver and [sleep I/O](../driver/power_io.c) use
`-O2` to unroll fixed register sequences. Both sleep callbacks match in
full, including the two writes to clear ADC control and the pending bit
set on restore. Button setup configures PR0 before PR1 and reads the
triggers in reverse order. The power switch pins PA8 and PA9 become outputs
during power-off.

The [board routes](../driver/spi_route.c) put SPI1 in slave mode on group B
for Main and SPI2 in master mode on group A for the LEDs. SPI0 has no role
in this driver. Opening it hits the assertion before any pad writes.
[Driver tests](../tests/diff_bus.py) also supply group B at the SPI2 route
lookup in both emulators. This exercises the alternate D+/D− output path
without changing the firmware's selection.

The [Main chip-select interrupt](../link/bus_select.c) tail-branches from
`0x1e0418e` to [transfer cleanup](../link/bus_idle.c) at `0x1e03dfa`. The
input sampler, SPI DMA operations and frame builder share that short-branch
code section. When preparing the [reply](../link/exchange.c), the interrupt
samples the right motor before the left. [Link tests](../tests/diff_link.py)
advance both levels together once per emulator step. Both implementations
read the left level three steps after the right, including with PA8 and
PA9 pressed together. The times from report entry and the full report
duration agree both with and without input power.

The [SPI sampling test](../tests/spi_sampling.py) changes each input one
guest step before, at and after its sampling point. It checks 216 complete
replies, including the checksum, for command 0x24 and a direct poll.
With both power contacts released, PA8 and PA9 are sampled at steps 243
and 248. The input power flag follows at step 255. If set, the handler
checks the USB link at step 259. Holding PA8 low skips PA9 and brings
these checks forward by five steps. The test also varies the host flags,
pairing state and both motor levels. The link test uses a different
instruction sequence in the reconstruction. The observed timing agrees
in emulator steps. Synthetic writes between instructions locate the
reads but cannot establish which updates can overlap on the board.

## Scheduled input and USB interrupts

The [scheduled input test](../tests/diff_input_loop.py) starts `user_main`
and idle on the PI32v2 scheduler. USB interrupts carry the bus reset,
address and configuration requests. The test clocks 31 bytes of a Main
request, lets the user task finish another tick and clocks the final byte
at each of the six axis and trigger getters.
The SPI1 interrupt publishes the complete sample while the task is running.
For example, interrupting just before left Y produces four XInput packets.
The first still carries the old left X, the second has all four new axes
with the old buttons, and both remaining packets have the new controls.
Interrupting between the trigger getters combines the old LT with the new
RT for one tick. The comparison also follows the mailbox, timer and software
interrupts, clocks out the full SPI reply and completes the SPI2 LED DMA.

With USB addressed but still unconfigured, the test raises the USB
interrupt for SET_CONFIGURATION at the start of a Main reply. The USB
handler runs only after SPI has armed the DMA for that response. The
first reply reports power only. The next reports the USB host. Both
command 0x24 and a poll follow this sequence under the modeled priorities.

## Sampling on XInput ticks

The timing tests start the user task with mode 10 selected. That is a
test input. On the cable path [startup](../link/bluetooth.c) selects
Switch. [Profile restoration](../tests/diff_dongle.py) accepts modes 15,
18, 19 and 20 in record 120 and falls back to Switch for other values,
including 10. When one-shot record 121 starts with `0x53`, the
[Bluetooth task](../tests/diff_bt_main.py) accepts the mode byte as
written. Both tests cover all 256 byte values. Supplying mode 10 in
the emulator does not show that Main requests it during normal operation.

The [XInput timing diagnostic](../tests/xinput_sampling.py) clocks the last
Main byte at fixed instruction counts from the first active timer interrupt.
The first XInput packet reaches `usb_send` after 2,097 guest steps.
The next two reports take A or B at step 6,226, LT at 6,284 and RT at 6,290.
For each boundary the diagnostic checks the exact step and the two adjacent
steps. It compares the complete reports and any extra transfer needed on
the next tick. All nine timings agree. These are emulator observations.
Hardware cycle counts remain unverified.

[USB report delivery](../usb/endpoint.c) reads the pause byte first. If it
equals 1, the compiled code skips the configuration byte. Otherwise bit 0
of the configuration byte selects transmission. Both builds reach the
send at the same guest step as the factory code. When input is active and USB is
unconfigured, both return in nine steps. All three users of the
[configuration bit](../system/arithmetic.h) invert it before testing it.
Keeping the inversion separate lets the compiler predicate the call
to `usb_send` instead of branching around it.

Run this check on its own from the repository root or as part of `make -C si practical`.

```sh
PI32V2_EMU_BUILD="$PWD/work/si/emu-build" PYTHONPATH=work/si/test-cpu \
  work/venv/bin/python si/tests/xinput_sampling.py si/out/sdk/application.elf work/si-reconstruction-v1.bin
```

The [configuration test](../tests/xinput_configuration.py) sends
SET_CONFIGURATION via IRQ 9 during the first or second active XInput
tick. The task reads USB_HOST separately for feedback and the periodic
report. The first tick can also send a changed report. Main has already
supplied a sample in both cases.

| Last IRQ arrival accepted on this tick | First tick | Second tick |
| --- | ---: | ---: |
| Both idle counters advance | 1933 | 1929 |
| Send the changed report | 2269 | No change |
| Send the periodic report | 2275 | 2245 |

All 27 comparisons agree. At step 2272 both processors defer IRQ entry
by one step inside the conditional call. At step 2275 both still send the
periodic report. One step later both wait until the next tick. The test
checks the next report and both idle counters at every arrival.
Run this test separately or as part of `practical`.

```sh
PI32V2_EMU_BUILD="$PWD/work/si/emu-build" PYTHONPATH=work/si/test-cpu \
  work/venv/bin/python si/tests/xinput_configuration.py si/out/sdk/application.elf work/si-reconstruction-v1.bin
```

The [XInput output test](../tests/xinput_output.py) raises IRQ 9 with
a vibration command in the EP2 DMA buffer. It checks the selected HID
bank, both motor requests, the kick levels and the current and following
EP1 reports. The last arrival serviced on the current tick is at step
6,641, 6,367 and 6,358 on the first three active ticks respectively.
All 18 arrivals around those cutoffs agree. Both the configuration and
output tests run in `practical`.

The [override latch](../feedback/rumble.c) is checked in the gamepad
loop on the tick after the left timeout reaches zero. When bit zero
is set, the whole latch byte clears before either motor advances.
Keeping the byte sample and low-bit inversion separate preserves the
EP2 timing above. Folding them into a single test delayed six commands
by a tick in the emulator. These checks do not measure hardware cycles.

Each case also checks a poll and a new Main sample on both ticks. All
72 replies agree, including the two zero motor bytes. XInput changes
the requests and kick levels in SI. The [exchange handler](../link/exchange.c)
copies those levels to the Main reply only in Switch mode. The
[local output routine](../driver/motors.c) returns without driving
a motor.

## Switch input during DMA

In Switch mode the same loop takes two handshake messages from USB OUT
endpoint 2 before the next tick. It consumes the two HID banks on successive
ticks, acknowledges the report mode, IMU and vibration commands and sends
64-byte replies on endpoint 1. When vibration starts, a direct SPI poll still
returns the previous motor levels. The next full Main exchange publishes
the new levels. Interrupting the six motion getters checks how each new
accelerometer and gyroscope reading enters the three-sample USB history.

The [Switch timing test](../tests/switch_timing.py) checks 22 SPI arrivals
during a scheduled tick. It clocks the last byte on both sides of all six
IMU reads and the two button bytes. At step 1621 the new B key reaches
the report while LB still has its old value. The following tick has both
new keys.

For 24 USB OUT arrivals the test checks the HID bank, both motor levels,
the periodic EP1 report and Main's cached and refreshed replies. A left
motor request through step 2220 reaches Main on the current tick. With
the left timeout running, the cutoff for the right motor is step 2208.
Later requests leave the standard report in place and start the motor
on the next tick. The model defers IRQ 9 for up to four steps during
the predicated call to `switch_send_standard`. These are emulator steps
for this workload.

Sixteen more arrivals check both sides of this decision for every
D-pad direction with A held. The hat conversion starts the jump table
with Right already selected. On Right the task can take the motor
command through step 2228. On Up it executes two more instructions
and accepts the command through step 2230. Moving Up to the first
case in C reversed the two cutoffs with this compiler.

Eight additional cases raise IRQ 9 while the SPI interrupt is preparing
the Main reply. Both lines have the same priority. USB runs after SPI
arms the response with the previous motor levels. A command serviced
on that tick becomes visible on the next complete Main exchange.

Four cases send a second vibration command while the task is removing
the first one. The factory clears the first HID bank with a byte read,
a mask and a write. At steps 2234 and 2235 the USB handler publishes
the second packet and sets both ready bits. The interrupted task then
writes zero from its earlier snapshot. The second packet remains in RAM
but the task skips it. Main sees only the left motor start. At steps
2233 and 2236 both commands take effect on successive ticks. The
reconstruction preserves this behavior.
