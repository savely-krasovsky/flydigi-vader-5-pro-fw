# Flashplay profiles and contacts

[SI 3.6.0.5](../README.md)

## Profile commands

[Flashplay commands](../profile/command.c) return the Main serial number and
SI revision, select the reporting mode, drive the motors and transfer a
profile in 16-byte blocks. The upload order adds a third axis, five motions
and twenty buttons after the macro steps. Reads follow native slot order.
Mode changes and status requests share a [20-byte status reply](../profile/status.c).
The version and profile reads reuse one 20-byte reply slot, separate from
the request. The dispatcher publishes an eight-bit length and copies that
many bytes into the mailbox. It then stages commands of up to 20 bytes,
including the empty write. The remainder of the local command is untouched.
The [Main exchange test](../tests/interop.py) checks both identity notifications
against the serial number and version exchanged over SPI.
The [write tests](../tests/diff/test_diff_gatt.py) check all 64 blocks in both directions,
feedback, checksums, subscriptions and the subsequent parameter request.
Both serial Write Requests and Flashplay Write Commands copy the incoming
value one byte at a time. Tests replace the next byte at each boundary of
a 20-byte write and trace an updated motor request through to the Main
feedback fields. The frame loop consumes the length before resuming input
reports.

The [running LE host test](../tests/diff/test_diff_hci_host.py) requests Main SPI DMA
completion between the two byte stores of a short motor command. The PI32v2
model leaves the interrupt pending until the end of the conditional block.
The handler samples both new levels and the next SPI transaction sees the
same pair. On the first command after connection, the [host task](../bluetooth/host.c)
restores four registers after its delay. The test samples the old levels
at step 14,075 and the new pair after four deferred steps at 14,076.
Instruction offsets from the radio interrupt are measured in emulator steps. This checks interrupt ordering in the model and does not
establish cycle timing or interrupt latency on the physical chip.

## Input and touch notifications

Flashplay sends [direct input and touch reports](../profile/report.c) on
separate [ATT characteristics](../bluetooth/notification.c). Both share
five outstanding credits. The touch path skips its first 30 attempts.
Both paths stage the full value before building the packet. The second
copy clears the high byte of the length. For example, the factory code
stages 257 bytes but copies just one of them to the packet. The ACL and
L2CAP lengths wrap separately after adding seven and three respectively.
The direct input path checks the subscription after reserving two
512-byte buffers. With the interrupt channel enabled and no subscription,
only the first buffer is freed. [Tests](../tests/diff/test_diff_flashplay.py) also run
the real PI32v2 heap. In that state both builds retain 520 bytes including
overhead for each of the first five attempts, then stop at the credit
limit. This measurement uses synthetic state and does not establish how
often that combination occurs on hardware.

The [cold-boot test](../tests/flashplay_boot.py) starts with an erased VM.
After calibration and IDENTIFY, a Main SELECT command starts LE advertising
on the same scheduler. A simulated Central connects, enables the HID input
CCCD at handle 25 and binds button zero to both motors through the UART
write characteristic. It then changes the binding to the left motor alone.
One input tick consumes that command without advancing the touch startup
delay. This phase supplies 51 SPI samples, including nine centered samples at
the end. It compares 21 complete notifications at handle 23, including
unused contact slots, and acknowledges them through the radio DMA banks.
Each contact reports release three times. NOR contents stay unchanged
after IDENTIFY.

A poll at the start of each frame sees the previous motor levels. Two
additional polls repeat the same button sample while the input task
publishes the new levels. The model asserts the SPI DMA interrupt 537
guest steps after chip select on press and 522 on release. Both images
return `49 00` on press and `00 49` on release. The profile stores are
interruptible.

The same connection then receives two direct `0x11` commands. On the
first, a poll 15,224 guest steps from the radio interrupt sees `00 00`
immediately before publication. On the second, a poll at step 15,206
waits four steps and returns both new levels, `19 06`. The input task
consumes the pending three-byte command between updates. Each poll uses
the same centered sample and the test compares the entire SPI reply.
These offsets describe this emulator schedule only. The [user task](../link/user.c)
now matches in full. The [motion selector](../profile/motion.c) starts
with a cleared activity flag when neither a binding nor the anchor
suppresses the sticks. This restores the missing step before the
selector publishes the two motion deltas.

Finally, the Central enables UART notifications by writing the CCCD at
handle 41. The notifications carry value handle 39. Main holds
Right, A and B while the peer changes the [profile output](../profile/output.c)
with command `0x41`. After the command is consumed, the first DMA bank
carries direct input and the second carries one release of all three
contacts. With the right stick moved, one more direct report precedes
the acknowledgement of the return to touch. The three contacts reappear
without another button press. Releasing the buttons produces three normal
release reports. These three additional SPI samples exercise eight touch
reports, two direct reports and two command acknowledgements. The test
checks each complete L2CAP packet in both images and the return of TX credits.

After SELECT, the test sends 62 input requests (`0x24`). These include
the 51 initial samples, four overlapping polls, four feedback checks
before and after the two direct commands, and the three samples during
the output change. The 29 HID reports at handle 23 exclude the UART notifications.

## Using a profile from Main

The [ARM and SI test](../tests/scenario/test_arm_flashplay.py) boots Flashplay from
erased storage. The Central enables HID and UART notifications, writes
an A+B binding with `0x51` and reads it back with `0x5f`. Upload offset
144 maps to native offset 193. The test reads from offset 192 and checks
the one-byte shift. Pressing A then B still sends two contacts. After
`0x53` rebuilds the chord index, the same Main input sends one contact
at the new position. The profile stays in RAM.

A held-A binding also returns `cc cc` on SPI. [Main](../../main/display/link.c)
disables companion feedback in Flashplay mode. The test follows those
bytes through Main's input mapping and checks that both grip timers
remain at their idle duty.

Two commands overlap the final repeats of a release. The user task's
saved PC and return address occupy bytes 4 through 11 of the next touch
buffer. A single contact overwrites byte 4. The remaining seven bytes
appear in unused contact slots and can differ between links. The test
checks the registers, the saved context immediately after the interrupt,
the actual buffer and the transmitted values. It reports the number of
differing address bytes and compares every other byte directly.

## Contact state and sequences

A [mapping](../profile/mapping.h) holds three axis bindings, fifteen motion
bindings, sixty button bindings and sixty sequence steps. At most six
[contacts](../profile/track.c) can move at once. A release occupies its slot
until the report producer acknowledges it. [Contact setup](../profile/start.c)
positions the track before sampling the two signed jitter bytes. It reads
the scale and curve fields after the callback returns. [Analog movement](../profile/follow.c)
uses separate ramps for continuous movement and triggered movement.
A [stick sequence step](../profile/sequence.c) samples the coordinates and
magnitude before marking the track engaged. Any nonzero engagement byte
survives the step, including values inherited from the activation word.
[Tests](../tests/diff/test_diff_controls.py) change the magnitude at first engagement
and verify the coordinates for all six normal and reversed stick steps.
The [tick handler](../profile/tick.c) selects the sequence before checking
for cancellation. If a binding changes during that check, the current
tick retains the original sequence type and uses the new source. A fresh
release activates its slot, resets the age and then records tick one.
The tests watch this transition on each of the six slots and compare the
order of controller and profile accesses throughout the tick.
`make -C si diff-sweeps` compares [normalization](../profile/axis.c) for all
65,536 signed stick pairs on one axis binding. This checks both the raw
and filtered coordinates. At a radius of 115, the second pass uses the
intermediate level of 128 even though the stored magnitude is 127.

## Direction buttons and chords

The [controls stage](../profile/controls.c) takes the button snapshot before
incrementing the touch report phase, then samples both sticks before
normalizing either. Changing the input at each boundary tests which frame
supplies the mask and the right stick, including phase wraparound.
The [direction classifier](../profile/response.c) returns one of four
directions. Its caller uses the low byte and clears the previous mask
for any other value. Only the component tests inject out-of-range return
values at this call. These two default branches account for eight bytes
of instructions that the standalone suite cannot reach through the real
classifier.

The [profile tests](../tests/gamepad_profiles.py) load and index complete
bindings, then pass Main samples through the gamepad service. They check
both release orders of a chord, stick takeover, all eight sequence steps,
and the lifetimes of taps and held contacts. A centered hold resets its
counter when the contact activates. Releasing it after twelve samples
ends the contact immediately. After thirteen samples it survives release.
A replacement waits two ticks. A pan stops when a stick binding takes
over and resumes after the right stick returns to neutral. When switching
to direct input, the release report holds three contacts. The remaining
releases follow in a second frame. With no more contacts to send, the
idle count advances. A frame starting at 601 clears all pending credits.

## Changes during a frame

Two tests inject a change to shared state during a frame. Replacing a
left follow binding before contact allocation makes the new contact
use easing. Publishing a synthetic third stick at the direction call
checks the held, ordinary and toggle motion paths. Normal Main samples
have two sticks. These probes leave the called functions intact.

During chord detection the gamepad service reads the first hold counter
before the active flag. Profile indexing can clear both tables.
Starting a new two-button chord can invoke the contact jitter callback.
The host retains the two original keep flags. When neither is set it
checks the updated hold counts against the three-frame chord window.

An exclusive left track arms a seven-frame hold and consumes its first
tick immediately. The left stick then stays blocked for six more frames.
The right stick clears its follow timers without this delay. Tests trace
the intermediate count and both timer resets, then release the blocker.

## Motion and output

[Motion processing](../profile/motion.c) samples both gyro axes before
publishing either. Held and bound movement use this sample even when
the published readings change. The response curve takes a local copy of
the stick coordinates. Its caller samples the profile gains after the
curve returns. A latched toggle bypasses the button lookup. An ordinary
binding samples its type after that lookup. A held track starts a
two-tick countdown. If its source is no longer active, SI consumes
one tick immediately. Otherwise it reads the current count after the
movement calculation.

Stick and binding actions publish the movement before
inspecting the contact cooldown and setting the timer. Direct contacts
keep their type across the source check and use the current delay.
An idle frame also publishes the zero delta before decrementing the timer.

The [Flashplay frame](../profile/frame.c) reads the uncalibrated Main axes
and forwards the selected feedback levels to the SPI reply. Each feedback
binding has a one-byte button index. Both modes skip `0xff`. A press tests
the low five bits of the index. A held binding uses a PI32v2 register shift
that yields zero for every index above 31. The explicit shift keeps the
poll timing and avoids shifting a C word by its width or more. The
[full input loop tests](../tests/diff/test_diff_gamepad.py) compare all 256 indices
in each mode against the original.

During [output](../profile/output.c) a contact packet carries three five-byte
records and a count. The builder overwrites only the selected slots.
[Tests](../tests/diff/test_diff_controls.py) compare all 17 workspace bytes when the
initial contents are identical. Across whole frames they compare the
count and populated records because unused bytes depend on stack history.
A direct report always has 20 defined bytes.
