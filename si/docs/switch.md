# Switch reports and commands

[SI 3.6.0.5](../README.md)

## Input and motion

[Switch reports](../switch/report.c) carry button and stick state, charging
indicators and motion history. Report 30 checks the IMU setting before
the first template byte is copied. The tests toggle that setting during
the copy and compare the three motion samples. [Report 31](../switch/extended.c)
also carries a 312-byte
[MCU response](../switch/mcu.c) and its CRC-8. The [tests](../tests/diff/test_diff_switch_report.py)
check USB and wireless packets, simulate polling and reassemble a synthetic
540-byte NFC tag from two replies of 245 and 295 data bytes. A nonzero
selector requests a single four-byte page, starting at page one.
The [NFC mailbox](../switch/mcu.h) holds up to four pairs of inclusive page
numbers before the first fragment. Write status samples the completion
flag before publishing the first response byte. The test flips that
flag during publication and checks each intermediate header change.
The [request handler](../switch/request.c) resets the command byte before
the poll count when starting a scan. A poll writes the two fields in
reverse order. A write continuation samples its page and length once
per section, then publishes progress after each tag byte. The tests
replace both fields during a transfer and check where each byte lands.

The same request cases run through the isolated handler and the complete
input loop. The RAM observer follows the MMU mapping of the 100-byte
request between allocation and release. A write reads the payload length
once, before storing page 4 or continuing a section. A separate test
replaces the shared mailbox after the first byte reaches the private
copy. The handler keeps that byte and the original length, then copies
the remaining bytes from the updated mailbox.

The full input loop sends the extended report before acknowledging the
NFC request. The [ACL callback tests](../tests/diff/test_diff_switch_report.py) replace
the request, status counter and read phase during transmission. A read
has already advanced its phase at this point. The handler clears only
the request byte on return. A status query outside scan mode increments
the replacement counter when reporting is enabled. An empty reply sets
the first byte to 0xff, clears the next seven and preserves the rest.

## Vibration

The [vibration receiver](../switch/rumble_receive.c) selects the transport
once per packet. Changing the selector during the ten-byte copy never
moves the remaining bytes to a different input offset. The receiver
tail-calls the [motor decoder](../switch/rumble_packet.c) across the other
Switch reports. They share one 1,794-byte code section so the linker can
resolve that short branch. The link also includes the traced [allocation
entry point](../system/malloc.c) used for the outgoing wireless packets.

## Subcommands

[Switch subcommands](../switch/subcommand.c) share a 49-byte reply on USB
and Bluetooth. The wireless request includes nine bytes before the report.
The [acknowledgement](../switch/acknowledge.c) publishes the input length
before sampling the pending command. Both routes prepare the HID header.
USB places only the reply in the endpoint mailbox. ACL sends the channel
and reply without the H4 packet type.

The [Switch command list](https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering/blob/master/bluetooth_hid_subcommands_notes.md)
identifies 17 operations that SI only acknowledges, including SPI erase
and GPIO read. They use the same generic reply as unknown IDs and can
echo a replacement command. IMU register read receives no reply. The
dedicated handlers keep their own IDs when the next request arrives
during reply construction. In report mode selection, USB publishes the
reply before changing modes. Bluetooth changes modes and raises the
report flag before sending the reply. The two command tables span
`00–38` and `40–52`. In the SDK layout build,
[the dispatcher and both tables](verification.md#factory-image-identity)
match the original byte for byte.

[Tests](../tests/diff/test_diff_subcommand.py) sweep all 256 command IDs on both routes,
compare the controller state at length publication, input sampling and
handoff to each transport, then exercise pairing, LED and IMU controls
and in-range transfers on the factory and user calibration pages.
On both transports SI reads the low and high SPI address bytes on
instructions 20 and 21 after entry. Replacing the request between reads
can combine the old low byte with the new high byte. The transport stays
fixed while the length is sampled after address publication.

## Mode and pairing replies

The mode reply copies the payload using the length from its local HID
header. Both routes take the first live button byte on instruction 300.
On ACL, commands `21` and `22` sample the rumble sequence after handing
off their response. Tests replace the byte just before and just after
the read for mode 4 and resume respectively. These are PI32v2 emulator
instruction counts for the tested paths, independent of hardware cycles.
When USB selects standard mode, SI publishes the mode byte on instruction
609. With ACL command `06` and argument `00`, SI sends the reply, calls
`bluetooth_disconnect`, requests the wired link and clears
`disconnect_pending`. It clears `hid_ready` on instruction 448. Tests
inject competing writes on either side of those two stores. Each count
ends at the observed store, before the shared return path.

Pairing chooses USB or ACL between length publication and input sampling.
The four wired pairing steps use a separate table. Replacing step 2 with
step 3 or vice versa during the reply copy leaves the sampled step intact.
Only wired step 2 marks the profile for saving. SI then reads the first
two peer bytes separately. Tests replace the address on both sides of
each read. An update between them can produce the vendor marker even
when neither address has that prefix.

Wired step 4 compares each request byte with a stored peer byte, starting
at opposite ends of the addresses. The first two reads occur on instructions
27 and 28, with six instructions between pairs. A mismatch restarts the
address exchange and reads the address again. The first button sample
occurs on instruction 294 in step 3, on 337 for a complete match in step 4
and on 360 plus six per matching byte for a restart.

## Payload transfers

[Byte transfers](../switch/payload.c) preserve the order of the firmware's
address exchange. Wired pairing sends the local address in storage order
and stores the peer from the last byte down. Device info reads the local
address in reverse order on both transports. The tests replace each
address after one byte and check the resulting mixed values.
Ordinary commands choose after sampling inputs. A link change at handoff
can still redirect the rumble prefix. For example, an SPI read can queue
its reply on USB and take the rumble sequence from the ACL frame.
USB reads the requested report mode after handoff. ACL reads it before
sending. Both routes read the HCI state argument after handoff and
the player lights argument before. IMU enable publishes the requested
state, then forces the flag on. Only USB checks for a new disconnect
request between these two writes.
