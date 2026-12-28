# Input, lighting and feedback

[SI 3.6.0.5](../README.md)

## Input loop

The [gamepad service](../input/service.c) processes input and dispatches
one report format per pass. In the layout and application links, LTO
combines the motor update, HID report builders, Switch request handling
and Flashplay stages with the input loop.
The component link keeps the individual stage entries for tests that
start between instructions of the factory loop. The differential runner
lists these cases separately. The layout suite combines full calls and these
stage probes, counting a visited instruction byte just once. The
independent application runs full calls only, including contact and
motor checks. The two reports stay separate.

[Input](../input/) expands eight-bit sticks to the full 16-bit range.
The local stick filter rotates through four samples per axis. After 32
warmup scans SI still learns local endpoints, then replaces the normalized
values with the four Main axes. The SPI interrupt can replace the frame
between any two reads. The [stick tests](../tests/diff/test_diff_stick.py) exercise the
dead zone, travel limits and these mixed samples at the getter boundaries.
The three stick routines share one input section under LTO to preserve six
short calls. The axis getters remain separate and read the live SPI frame.

The IMU history keeps three samples per axis. Tests follow a sample from
a `24` request through the history to the Switch report.

The [gamepad service](../input/service.c) takes a Main sample, updates Home
button timing, motor feedback and inactivity counters, then dispatches
the current report mode. The USB XInput path refreshes the sticks and
report nine times before taking that sample. The [XInput encoder](../input/reports.c)
reads right Y, right X, left Y and left X before writing the first report
byte, then samples each trigger just before writing it. The six reserved
bytes are cleared individually. The packet writer sees the workspace
through the address of the incomplete storage type, so the compiler keeps
byte accesses even at an even offset in the shared buffer.
[Endpoint tests](../tests/diff/test_diff_endpoint.py) replace the inputs after each
axis read and each of the 20 byte stores in turn. They check both the
intermediate and published reports. The shared hat byte first
holds a four-bit direction mask in clockwise order. It then takes the
corresponding eight-way value or 15 for neutral. The Switch and Bluetooth
Xbox reports use the buttons sampled by activity tracking. The latter also
keeps both trigger readings across hat conversion and maps the entire upper
half of the hat nibble to neutral. [Loop tests](../tests/diff/test_diff_gamepad.py) replace
the live inputs during conversion and verify which sample is sent. They
also change all four axes after each wireless report byte. Xbox samples
right X after sending both left coordinates to the work buffer. Switch
publishes the first packed byte of each stick before reading Y and uses
the same four coordinates again for the simple report. The tests compare
RAM, USB endpoint data, HCI packets, queued messages and the complete
Flashplay touch report. A four-frame press, hold and release trace checks
the first contact and both motor outputs together. It covers all four
output modes as well as direct input, which skips contact processing
but still drives the feedback binding.

## Stack and mapping state

The loop saves thirteen words and reserves 52 bytes for local variables.
The Flashplay input starts at offset 0, the wired stick snapshot at 16
and the touch report at 24. Switching to direct input releases previously
active contacts. When one or two slots are released, the remaining slots
retain their previous contents. Tests seed the buffer with different
bytes in each position and check all 16 bytes sent to the host.

The [motion mapper](../profile/motion.c) uses a single pair of signed
coordinates for the whole frame. The tests trace all seven curve call
sites, including a virtual stick becoming active during the right-stick
curve. Both arguments point into the same 52-byte local frame. An
ordinary binding scales the selected stick. A priority binding can
replace it with a later input and adds its curve bytes as offsets.

## Local profile gesture

The tests inject the [local profile gesture](../input/feedback.c) at the
sample boundary. The Main button map does not produce it on its own.
Moving Y below 64 or above 192 latches the gesture until Y returns
to 113 through 143 or the button is released. The upper stop still
refreshes the override even if the level was already 184.
A request to lower an already disabled rumble profile still writes
zero to the byte shared with the Bluetooth command handler. It leaves
the change flag and override alone. Ordered RAM checks include this
write, the mapping, both report paths and the USB endpoint buffers.

## LED transfer

[Lighting](../lighting/) holds the 22 power-on
patterns, each with ten RGB frames. The ARM interoperation test decodes
Main's default LGHT record and checks all 320 bytes against the first
bank. It then sends an edited profile through `31` and sends direct colours
through `33`. SI uses the completion pointers in its RAM initializers.
The test checks the stored pattern, all 241 bytes sent to the strip and the
completion IRQ. Creation, waiting and posting run on the target CPU.
The SPI1 interrupt handler for command 33 gets the RTOS interrupt error
when it waits. It continues with the transfer. The completion interrupt
then increases the count from one to two. A task sending a frame consumes
a token before starting the transfer.

The [SPI2 transfer](../lighting/led_transfer.c) expands each colour byte
most significant bit first. At 8 MHz a zero uses two high clocks and a
one uses six. The DMA buffer holds the 240 pulses and one final zero byte.
Its word alignment is required by [the DMA driver](../driver/spi_dma.c).
The [lighting tests](../tests/test_lighting.py) check every channel value
and the ownership transfer through the completion interrupt.

## Motor profiles

The [motor profiles](../feedback/profile.c) give the left motor a ten-tick
kick and the right one five ticks before scaling the requested amplitudes.
The [level selector](../feedback/level.c) samples the profile once. It writes
the minimum and maximum in that order before sampling the kick counter
and, if needed, the active flag. [Motor tests](../tests/diff/test_diff_rumble.py) change
the profile after the minimum and replace both controls after the maximum.
The [motor tick](../feedback/rumble.c) updates the latched levels. Main reads
them through the next Switch exchange. This SI
revision's local motor output function returns immediately. The ARM
test runs ten complete input frames after an amplitude request. It checks
both levels at each frame, then reads the result over SPI. Only the
component link exposes a separate tick for the tests that start inside
the original loop. The [Switch decoders](../switch/rumble.c) have
separate USB and wireless acceptance rules. Both channels on a given
transport share a history byte. Wireless tests the original high-band
bytes against five silent pairs. Setting bit zero of the amplitude byte
extends the frequency and activates all five. An active high band suppresses
ordinary low expansion but still allows a preset to update history.
For ordinary expansion SI stores the raw low amplitude, removes its
offset of 64 and then doubles that value.
The history test checks each write, including presets and the silent
value 96. `make -C si diff-sweeps` sweeps all 65,536
bit patterns for each two-byte field in isolation. This does not cover
all four-byte combinations.
