# Bluetooth host

[SI 3.6.0.5](../README.md)

## Command transport

The [host command encoder](../bluetooth/hci.c) uses 40 [HCI command
descriptors](../bluetooth/commands.c). Tests compare packets at the transport
callback for every descriptor. The fixed descriptor table must set a count
with `L` or `Y` before `V`, `X` or `Z`. An `X` field consumes words and leaves
the converted byte count for the next field. The [transport tests](../tests/diff/test_diff_hci.py)
check this sequence and an event with all 255 parameter bytes.
They also cover the create and disconnect
paths with all 256 mode byte values. Create Connection reverses the six
address bytes. Mode 15 uses packet types `cc18`, scan repetition 1 and
clock offset `e433`. Mode 19 uses `3318`. All other modes use `3306`.
The ARM test sends a pairing request while a connection is pending and
checks the HCI Disconnect command before the nonvolatile write and reset.

## Mode selection and host startup

The [Bluetooth main task](../link/bluetooth.c) consumes the one-shot mode
record, schedules pairing or reconnection, and switches between cable,
Classic and Flashplay operation. [Mailbox tests](../tests/diff/test_diff_bt_main.py)
compare delays, records, outgoing HCI commands and input reports. They
verify the 80-byte task frame with the mailbox at offset 16, the reversed
page address at 50 and the wake record at 56. The latter leaves byte 4
and bytes 6 to 23 untouched.

Startup publishes the saved mode and action, clears the record, then
samples both fields again after the storage callback. Each action has
its own mode switch. Pairing preserves the mode delay. Both resume and
explicit reconnect clear it, but only the latter sets the connect request.
The tests replace both fields during the write and check all three actions.

Reconnection samples the mode after the ROM copies the saved peer but
before clearing control readiness. Pairing samples it after the clear.
When HID is down the task consumes the entire disconnect byte. Only its
low bit triggers an outgoing request and stops both motors. Switch simple
reports write the report ID first and then sample the other eleven bytes
individually. The tests change each following byte while the previous
one is in the packet, on both Bluetooth and USB paths.

During Flashplay shutdown, the task publishes wake mode before setting
the wake delay. Disconnect carries the low 16 bits of the
stack pointer. Passing the two-byte LE handle as a structure reproduces
this behavior. The PI32v2 ABI puts a copy at the start of the outgoing
argument area and passes its address. The HCI encoder reads this native
argument slot as a word, so the tests compare the entire packet and
the handle copy. A typed integer access through `va_arg` would not be
valid for both a promoted Classic handle and an aggregate argument.
`hci_word` uses the compiler's fixed-size copy intrinsic to read the
object representation of the aligned slot in the freestanding build.

## Host queues and connection state

The [host task](../bluetooth/host.c) shares its H4 event queue with the
controller. When the host starts, the task looks up the current owner
again after allocating the arena, clearing it and creating its buffer
pool. The [host tests](../tests/diff/test_diff_host.py) transfer ownership at each
boundary. During a failed Classic connection the host publishes the retry
action before the delay. When saving a Flashplay profile it publishes the
signature before the flags. The tests sample the intermediate state of
both pairs. They also compare the order of the wired request and wireless
selection changes. A remote user disconnect can request USB before the
selection clears. Timeout processing clears the selection first. An LMP
timeout also clears the pending disconnect. Toggling the retry flag as
soon as USB is requested confirms a final flag read before advertising
resumes. The host can still withdraw the wired request at this point.

The host mailbox fits eight words before the address scratch space.
The [H4 transport](../bluetooth/transport.c) copies events into the host
pool and posts the original ACL packet pointer with a separate length
word. Only the low 16 bits of the input length reach the queue. The
inbox test changes both sources before the task runs. The copied event
keeps the original interval, while Classic and LE dispatch see the new
channel IDs. Each dequeue preserves the unused words of the inbox.

When an LE connection opens, the task takes a separate six-byte address
snapshot for each of the ten saved peers. The tests change each octet
between two history entries. When sending the four SMP replies the host
reuses one short H4 buffer and reads both handle bytes for each packet.
The tests change the handle after each transfer.

The [startup sequence](../bluetooth/host_init.c) normally sends
one command and waits for an event. Advertising parameters and data go out
together. The host calls the BR23 ROM copy routine even when the scan
response is already in place, then samples its length again for HCI.
[Startup tests](../tests/diff/test_diff_host_init.py) change this length during the
transfer and observe the host state when the incoming link is announced.
The 1,106-byte sequencer reloads the active host after the transport call.
The tests replace it during Read Local Version and check which instance
receives the waiting step. On the initial Switch page a peer change during
the first two address writes affects only the following four bytes.

Startup and [LE disconnect recovery](../bluetooth/host_resume.c) share
[advertising commands](../bluetooth/host_advertising.h). The tests observe
the six-byte undirected address 32 bytes below the entry stack pointer
during startup and 38 bytes below it during recovery. The initial Classic
page uses a separate six-byte address 26 bytes below the entry pointer.
Disconnect recovery sends the four commands without waiting for replies.
It advances the live step byte after each transport callback. A fifth step
only records completion. Tests replace the byte during each command and
check the resulting payloads, including a wrap from 255 to zero.
A [restart](../bluetooth/host_start.c) reuses the existing pool.
The [host tests](../tests/diff/test_diff_host.py)
inject events through the real transport and observe commands, delays and
outbound ACL packets. They also cover the Switch report interval in sniff
mode, Classic HID channel setup and LE key distribution. On receipt,
the [ACL dispatcher](../bluetooth/host_acl.c) routes by the low handle byte.
The host task uses the full twelve-bit handle to choose the packet pool
on release. Tests deliver
both transports to the running host task and observe the release calls.
The task reads the low byte first, then the high byte. A test substitutes
a different packet before dispatch. The dispatcher reads the low byte
again, while the task returns the buffer to its original pool.

The legacy PIN reply declares four significant digits. The command
encoder copies a 16-byte field. In this build the remaining twelve bytes
contain the two clock names `uart` and `plnk`, their terminators and the
first two entries of the port D wake pin list. The [shared literal
layout](../reconstruction/literals.h) keeps that read within a single object.
The clock and wake drivers use the same fields. The host test compares the
complete wire reply, including the otherwise unused bytes.

The Classic and LE paths write the low channel byte before reading the
high byte. LE reuses the handle byte that selected the path, stores both
bytes including the flags and then masks the handle to twelve bits.
The request record receives the original channel even if the current
channel has changed. [Header tests](../tests/diff/test_diff_host.py) change the packet
and the shared fields between individual stores.

## Inbound ACL

The LE host reads the attribute type before publishing the request channel.
For Find By Type Value it reads the service UUID later. For a connection
parameter update it uses the original connection handle and identifier
but reads the opcode after publishing the channel. Tests change each
field at this boundary and compare the reply and the saved identifier.

The original inbound ACL routine spans 9,630 bytes including jump tables.
The [dispatcher](../bluetooth/host_acl.c) and the Classic, LE, GATT, serial
and Flashplay handlers use link-time optimization. The transport supplies
a separate HCI sender for outgoing ACL packets. Channel configuration and
Flashplay status replies retain their own call frames. The region report
maps the inbound range to the common entry. The routine saves 52 bytes
of registers and reserves 872 bytes for locals. The
[SDK layout build](verification.md#factory-image-identity) reproduces the
entire range, including the jump tables.

The dispatcher owns the [reply buffers](../bluetooth/acl_reply.h)
for a single ACL dispatch. Immediate SDP search responses, Classic signaling
and three ATT declaration lists share one slot. LE parameter updates and
all three pairing responses use the primary ATT area. The channel
configuration request has a separate frame. Tests compare transport
pointers and check that Classic and LE assign CIDs 1 and 5 respectively.

The [ACL tests](../tests/diff/test_diff_le_acl.py) prefill the 382-byte history
record at offset 78 from the local stack pointer in both builds.
Short reads replace only the supplied prefix before the in-place update.
The [GATT tests](../tests/diff/test_diff_gatt.py) check the Main serial buffer at 60,
the Classic buffer at 460, the Flashplay command and selector at 560
and 580, and the 255-byte ATT value at 617. The two Flashplay status IDs
occupy offsets 584 and 588. Version and profile reads reuse a 20-byte
wire buffer at 593, followed by the acknowledgement at 613. GATT tests
seed all 33 bytes from the first ID to the end of the acknowledgement
and compare even the bytes left untouched by a short reply.

In both links the seven-byte SMP feature or Main revision slot starts at
offset 3. The 50-byte primary H4 reply starts at 10. The three largest
ATT declaration lists use a 53-byte view that overlaps the first three
bytes of the inactive serial or confirmation slot at 60. Tests check
those last three octets and the untouched 13-byte tail.

[Write Requests and Write Commands](../bluetooth/gatt.c) dispatch separately.
Neither copies the ATT header into the first three bytes of the ACL frame.
The write tests seed those bytes with different markers and check that
each marker survives requests, commands, reads and full declaration lists
on the same stack. They compare the outgoing packets and the remaining
73 bytes of the reply workspace. The [host task test](../tests/diff/test_diff_host.py)
compares the full 78 bytes before the history record through the mailbox.

## Classic signaling and SDP

[Classic signaling](../bluetooth/signaling.c) handles incoming and outgoing
SDP and HID channels. [Connection requests](../bluetooth/channels.c) stage
a 17-byte H4 template in a 100-byte buffer, as in channel configuration.
The host writes a new identifier, copies the template including its
identifier of 2, then restores the new value. [Tests](../tests/diff/test_diff_channels.py)
observe all three writes and check the 16-byte ACL span and the unused
83 bytes on the stack when the host sends the request. Changing the
channel ID, identifier and handle just after the copy shows that only the
handle is sampled again. A second change when the identifier is restored
leaves the outgoing handle unchanged.

When configuring RFCOMM the host reads the two bytes at offset six of the
constant table, between the HCI format strings
and the device names. They are zero in the image. Changing only this pair
in the emulator changes the outgoing channel ID in both builds.
[Tests](../tests/diff/test_diff_signaling.py) compare the
signaling branch directly with the factory ACL entry on CID 1. They
follow the control and interrupt channels through configuration and check
that a peer disconnect requests the correct link or cable transition.
A Configuration Request selects the peer CID by matching HID control
first, then interrupt. An unbound CID falls back to SDP even when
RFCOMM was selected for the preceding connection. This explains the
unvisited RFCOMM case in the factory configuration response.
An incoming HID interrupt request reads its source channel after the scan
command returns. A disconnect response echoes the incoming channel, then
uses the current source channel to decide whether HID setup should start.
The tests replace both values in the transport callback. They also change
the shared fields after each channel argument is published. Configuration,
disconnect and information replies keep the original handle and request
ID. A successful connection response installs the destination from the
packet even if the shared argument has changed.

The [Classic ACL dispatcher](../bluetooth/classic_acl.c) routes by local
CID. [Tests](../tests/diff/test_diff_classic_acl.py) submit complete ACL frames, check
SDP transactions and compare both HID channels. The dispatcher retains
the request ID and the two argument bytes while publishing the header.
In mode 19 the next Main exchange returns the Xbox rumble percentages
scaled to 0–255. The left level comes from the saved header. The right
level and both timeout decisions use later reads of the packet.
In mode 18 the rumble report and MCU request are copied one byte at
a time. Only the MCU mailbox includes the ACL header. The tests change
the input between successive reads to check these boundaries.

Immediate SDP search replies use the connection handle from ACL routing
and the two transaction bytes received on this request. The destination
channel is read when building the reply. The tests replace each field
after both transaction bytes have been published.

The Classic [service database](../bluetooth/services.c) describes the HID
and PnP records in modes 18 and 19. The [SDP tests](../tests/diff/test_diff_sdp.py)
reassemble 64-byte fragments, parse the data elements and verify both
report maps, channel numbers and device IDs. The host selects fixed HID
and PnP extents even when the length encoded in a service record changes.
Stepped tests change the phase and continuation word during header output
and replace the source pointer and offset during a fragment copy. The
current fragment keeps the values it already read. Nine queries complete.
For a Switch search restricted to the HID service, the original did
not return from the final one-byte fragment in the emulator. Only the
preceding six fragments are compared for that query. The [response
builder](../bluetooth/sdp.c) preserves the original length arithmetic.

The database and builder use link-time optimization. Continued fragments
sample the record pointer and the 16-bit continuation offset after the
header call, then index bytes within that snapshot. The two SDP routines
share a 658-byte code section for short calls to the header writer. The
1,234-byte service database has a separate layout check.

## GATT and attribute access

[GATT discovery](../bluetooth/gatt.c) selects [prebuilt responses](../bluetooth/gatt_database.c)
by profile and handle range. The serial profile advertises MTU 133. HID uses MTU 23.
Find Information and most characteristic lists reuse the same H4 reply
area. The revision and input/output lists at handles 12–16, 17–33 and
23–33 use a second buffer. The largest primary replies need 53 bytes.
Fixed attribute reads reuse the primary buffer. The device name and the
first report map fragment go into a 255-byte value buffer immediately
below the saved registers. Tests check all three factory stack locations
and require the source build to reuse distinct buffers without prescribing
its private frame offsets.
[Discovery tests](../tests/diff/test_diff_gatt.py) exercise every nonempty subrange
of handles 1 through 53 and the open end 65535 for Find Information and
characteristic discovery. The tests compare returned packets, silence,
request identifiers, delays and the request for LE connection parameters.

The [ACL send API](../bluetooth/hci.h) takes a 16-bit byte count. Both
Find Information responses pass their selected length through this
interface. The [Read Blob response](../bluetooth/att.c) takes an 8-bit
payload length. [Tests](../tests/diff/test_diff_att.py) cover 0 through 244 bytes,
leaving space for the headers and the extra byte copied by the host.

The [attribute reader](../bluetooth/attributes.c) exposes Main's BCD version
as the GATT Firmware Revision string. The host updates the seven characters
in RAM, reads the length from the writable ACL header and copies the full
17-byte H4 template. It then samples the live connection and channel.
The ARM interoperation test sends
`0x7228` via the SPI client and reads `7.2.2.8` from an emulated LE peer.
The touch report map contains three contacts and an eight-bit count.
Tests reassemble its 196 bytes and check every Read Blob offset from 0
through 196, including the final update to the control state. The handle
is captured from the packet. The offset is read from the shared request
after publishing the report-read flag. One extra octet is copied but not
sent. On the final fragment this is the first Usage Page byte of the
adjacent Switch descriptor in the [report catalog](../reconstruction/report_catalog.h).

## Serial and attribute replies

The [serial profile](../bluetooth/serial.c) carries product information,
rumble settings and image downloads. [Serial tests](../tests/diff/test_diff_serial.py)
compare partial and full fragment groups, rejected sums and timeouts.
A synthetic 731-byte image travels through ATT writes, the task mailbox
model, the actual update worker and the simulated NOR. Tests capture the
notification payloads before HCI allocation. No device is involved.

The [ATT replies](../bluetooth/att.c) carry the active handle and CID.
[Packet tests](../tests/diff/test_diff_att.py) check every transmitted byte, including
MTU exchange, discovery, errors and long reads. The two-byte read helper
returns the high input octet followed by zero for both real callers
and for synthetic values. The LE parameter request bypasses the host
transport and uses a separate signaling identifier.

## LE connection state

The [LE host](../bluetooth/smp.c) uses [software AES-128](../bluetooth/aes128.c)
for legacy pairing and private address resolution. This is separate from
the radio's AES and CCM peripherals. Tests use the FIPS 197 block example,
the Bluetooth Core `c1` and `ah` examples, and synthetic peer records.
The single-block [driver](../driver/crypto.c) and [CCM driver](../driver/ccm.c)
move four words per block with the BR23 port at `0x1e4300`. Both use
`-O2` and the same LTO link as the interrupt routines. The CCM entry
retains both transfer directions and the full header interface, even
though both LE callers supply a one-byte header. The [port tests](../tests/diff/test_diff_ccm.py)
check the order and values of accesses to the peripheral registers.

The six software AES functions occupy one 702-byte unit with local calls.
[Transfer tests](../tests/diff/test_diff_aes128.py) check the 16-byte input copy, the
ten ShiftRows and nine MixColumns copies, the output copy and the final
clear. They check the same sequence with separate and in-place buffers.
The [SMP block routines](../bluetooth/smp_block.c) share the byte-order
conversion used by both operations. The tests cover every byte alignment,
in-place reversal and an XOR destination shared with either input.
[LE ACL tests](../tests/diff/test_diff_le_acl.py) compare signaling and SMP traffic,
including the update and reload of the ten-slot peer record. The incoming
address is compared against the first slot even when the saved index
points elsewhere. The test supplies both matching and distinct addresses.
