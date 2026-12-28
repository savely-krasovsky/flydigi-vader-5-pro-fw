# Classic Bluetooth

[SI 3.6.0.5](../README.md)

## Classic discovery and link control

[Baseband commands](../bluetooth/classic_device.c) maintain the local name,
scan parameters, event masks, class of device and response data.
The [scan policy](../bluetooth/lmp_scan.c) cancels the retry timer before
asking the radio to [release its scan](../bluetooth/scan_stop.c). Internal
radio transitions use the same release code without cancelling the retry.
Both timer cancellation entries [wait for a pending post](../system/timer_cancel.c)
and remove the callback from the current task's queue. The timer task
reclaims the record on its next pass.
[Reset](../tests/diff/test_diff_discovery.py) cancels a pending page, both scans and
the supervision timer. The controller sends the cancellation event before
Command Complete. The [scheduler](../bluetooth/activity.c) shares three frames
between discovery and established links. The [idle activity](../bluetooth/radio_idle.c)
uses a separate deadline when an upcoming radio event limits sleep.

[Inquiry](../bluetooth/inquiry.c) uses 1.28 second units at the HCI boundary.
The [result tests](../tests/diff/test_diff_inquiry.py) check the short and extended
forms separately. In the short form an extra zero before the class of
device shifts the subsequent arguments. The low clock-offset byte reaches
the RSSI field. The extended event reports the signed RSSI and the 48 bytes
of response data in their expected positions. The duplicate filter compares
30 CRCs but increments the index before writing a new signature. The 30th
write overlaps the count and limit. The test checks both resulting bytes.

[IRQ 27](../bluetooth/classic_rx.c) checks each allocated frame once per
receive clock. [Discovery](../bluetooth/discovery_irq.c) decodes the 18-byte
FHS packet, adjusts the piconet clock and passes the frame to the new link.
The tests follow paging in both roles, clock wrap, alarms, extended results,
[role switches](../bluetooth/role_rx.c), control traffic, fragmented ACL packets
and [test-mode loopback](../bluetooth/radio_test_rx.c) on both DMA banks.
With `SI_RAM_ORDER=1`, they compare individual accesses to discovery
owners, DMA descriptors, link records and both ACL pools. The inquiry
result callback can replace its owner. Its remaining count and deadline
use the same request after the callback. Role rollback retains the scan
selected before sampling the DMA toggles.

A role scan can see a new receive clock before either bank is ready.
The scanner retains its previous bank number, initially `0xff`. At
`0x1e249e8` the original reads the status halfword at frame offset
`40 + 2*255`. If the status is bad, the controller clears the high
ready bit and sets bit 14 at `32 + 2*255`. Both halfwords are in the
Classic exchange RX pool for every frame. The test drains a rejected
packet, then advances just the receive clock. It checks the accesses
on all three frames with either toggle and leaves the RX pool intact
before the interrupt.

A test control packet marks the opposite TX bank empty on the frame
that supplied the toggle, then submits to the selected bank on the
current frame. The tests cover either bank with the other still busy
and a frame handoff between those operations. Test mode polls the
transmit pattern after retiring each packet. On `TEST_OFF`, the
context has already been cleared and the BR23 reads
the `started` byte at physical address 10. This is RAM below the first
routine at `0x40`. The SDK's `bredr_dut.o` uses `allow-nullptr-deref`
for this handler. The corresponding `-fallow-pointer-null` applies to the
[test receiver](../bluetooth/radio_test_rx.c) and its
[TX service](../bluetooth/radio_test_tx.c). With `SI_RAM_ORDER=1`, the test
checks both TX status reads. If the second RX bank also has a sync-only
packet ready, the same interrupt checks `started` once on RX and twice
more on TX. The test checks all five reads in either bank order.

The vendor search timeout clears its global request pointer before computing
the address for event `0xef`. The resulting six bytes at `0x5c` come from the
first few instructions of `p33_and` in RAM. Both links put the
[PMU bus](../driver/p33.c) at the start of RAM code so this packet remains
the same after linking. The IRQ test compares the whole event, including
the address copied from RAM. Changing the code at this location can
change the packet.

[Vendor paging](../bluetooth/random_page.c) samples the phase bit after
`radio_open_link` returns at `0x1e2578e`. Opening a link can release the
search request. Its only allocator, `bt_malloc`, reserves space in the
static ACL TX pool. The receiver saves the byte offset in that pool
while the request is live. The IRQ tests check both the ordinary handoff
and immediate reuse by the firmware allocator during link notification.
Reusing the slot clears the sampled phase without changing the clock
offset already programmed in the frame.

[Link control](../bluetooth/link_control.c) distinguishes an existing link
from a peer that needs paging for a name request. Inquiry and Write Class
of Device use the same [24-bit reader](../bluetooth/bytes.c) at offset zero.
The linker promotes its three byte loads to scalar arguments. The tests
enter through the HCI queue and through the controller task interface. They also check
the role callback arguments, the fixed first page returned for extended
features and the two clock-offset paths. Both feature queries resolve the
handle again after Command Status. A transport callback in the test moves
the handle to the other link. Cancelling inquiry through HCI uses the
command event buffer. Internal cancellation uses the Classic event buffer
for the same three wire bytes.

Link control writes only the opcode for commands `0x042d` through
`0x042f` and `0x0c60`. A direct call after Accept Connection retains the
role at entry SP minus 40. After a mailbox wait, the word at SP minus 104
holds the return PC `0x1c7e` from `queue_receive`. The slave handler reads
the word for `0x042e` and `0x0c60`. Only the first of these reaches the
handler through HCI. The baseband dispatcher rejects `0x0c60` as an
unknown command. The [role listener](../tests/diff/test_diff_link_control.py) checks
both callers with synthetic inputs and compares the command events.
These values depend on frame reuse by the tested compiler. C does not
specify the contents of an unwritten local field.

[Policy commands](../bluetooth/link_policy.c)
control role changes and [sniff negotiation](../bluetooth/sniff.c). The
[receive window](../bluetooth/sniff_window.c) grows around its nominal centre.
The controller carries a borrow from the bit offset into the slot clock.

## Classic link establishment

The [common decoder](../bluetooth/lmp_receive.c) reads the transaction bit
before dispatching a packet to any of the role handlers. The primary
opcode is still shifted at this boundary. The argument of an Accepted
packet uses the unshifted number. The [decoder tests](../tests/diff/test_diff_lmp_receive.py)
exercise both transaction IDs, vendor commands, feature pages and the
outgoing connection sequence up to the link key request. For Test Control,
the allocation result belongs to the link current at allocation return.
The decoder clears the selected block, then looks up the destination
again after the ROM fill. The tests change the link at each call boundary
while interrupts are masked.

The decoder shares register allocation with the little-endian word
reader and the active eSCO check. Power decrease takes the low byte of the
controller result, then sends the minimum-power indication on the current
link. A vendor acknowledgement of command 102 sets bit 1 of the controller
update word at `0x4ecc`. The pending RF calibration byte at `0x4ec8` is
independent. The test seeds both fields and checks the intervening bytes.

The [master](../bluetooth/lmp_master.c) and [slave](../bluetooth/lmp_slave.c)
dispatchers share [link state helpers](../bluetooth/lmp_machine.c).
They advance through multiple steps for one input. The initiator reloads
the stage on a negative host key reply before reading the next step.
A connected link can enter a role switch directly. Both paths are
checked against ordered reads and writes in the emulator. A role change
can pass the same input to the newly installed handler. The [role tests](../tests/diff/test_diff_lmp_role.py)
drive the slot timers through IRQ 28. The [sniff scheduler](../bluetooth/sniff_schedule.c)
works in both native and link clocks and accounts for a second link.

The [incoming tests](../tests/diff/test_diff_lmp_slave.py) start at a radio link event,
wait for the HCI host to accept, then submit a peer challenge. The
controller defers its answer until the host supplies the key. A negative
reply rejects the challenge and allows the peer to initiate PIN pairing
on the same link. The SDK profile follows both paths to the encryption
change event. It also exercises the [outgoing paths](../tests/diff/test_diff_lmp_legacy.py)
through encryption with a stored key, a link key notification after PIN
pairing and a detach on an incorrect response. Both CPUs receive synthetic
addresses, challenges and keys. The tests compare the protocol, timer and
memory effects. They do not establish radio interoperability.

An incoming link can also initiate a local challenge on a host request.
The test checks the request event, ignores an unrelated command and waits
for the peer after sending the challenge. In the original dispatcher the
local PIN, local SSP and key-change stages share the default assertion.
The role tests stop at that boundary and check the stage and step already
written to the connection. They do not claim that these paths complete.

The [responder](../bluetooth/lmp_pair_role.c) processes the remote confirmation
before consulting the local one. A peer decline still waits for a host
decision before reporting failure. A host decline sends a rejection only
after the peer confirms. The [confirmation tests](../tests/diff/test_diff_lmp_pair.py)
check the pending states and failure notifications in both directions.

The [numeric comparison test](../tests/diff/test_diff_lmp_association.py) connects an
initiator and a responder with different addresses and random inputs.
Each endpoint runs in two emulators. Before each transfer the test compares
the outgoing LMP packet byte for byte and forwards the rebuilt packet.
Each 31-packet exchange covers capability negotiation, public key fragmentation, the
number shown on both displays, host confirmation, DHKey checks and mutual
authentication. The test checks key notifications and workspace release.
The responder draws two nonces before sending its first commitment.
Starting at capability exchange, the test runs with each assignment of
baseband roles. The initiator determines the transaction bit on all 31
packets. Both [pairing handlers](../bluetooth/lmp_pair_role.c) use the current
baseband role when supplying the addresses and nonces to the SDK.

## Classic packet ownership

BR/EDR uses separate [transmit](../bluetooth/lmp_packet.c) (3 KiB) and
[receive](../bluetooth/bulk.c) (12 KiB) pools. The link manager also takes memory from the
receive pool. The two links have independent percentage limits. A receive
allocation checks the current usage before charging the complete block to
the link, so a single packet can push usage over the limit. With the transmit
pool full, the packet allocator waits on a semaphore. The test stops at
that wait and checks its arguments. It does not simulate radio transmission.

The common Classic section starts at the word-oriented random number
reader. Its 17 functions share short branches across the event, packet
and link manager modules. In particular the completion event jumps back
to the event encoder and the fixed-length random request jumps back to
the word reader. The layout link places the entire section at once.
The comparison still checks each function separately.

The [audio queue](../bluetooth/audio_queue.c) counts announced L2CAP payloads
and completed packets held for the codec. Flushing a channel discards its
continuation fragments across intervening control packets, preserving other
traffic. The receive-space query returns zero every tenth pending retry.

The [link manager](../bluetooth/lmp.c) uses two 144-byte connections. Its
request and response paths select the transaction bit from the local role
and the incoming transaction, respectively. Setup and detach requests set
separate flags before allocating a packet. The tests follow those requests
into the [control queue](../bluetooth/baseband.c), including the 20-tick delay
on detach. Exchange-memory tests compare both TX descriptors, the control
and user queues, and cleanup of shared packets in test mode. Some fields
of the radio scheduler and link state are still unidentified.

The [Classic RX path](../bluetooth/radio_rx.c) drains two DMA banks in toggle
order. It handles hopping and exit from sniff mode before the controller
mailbox. For ordinary ACL input it can keep a partial L2CAP frame on the
radio link. [Slot tracking](../bluetooth/radio_tracking.c) runs at most once
per drain, even if both banks report synchronization. The receiver samples
the two RSSI words high first and uses the low sample to request a change
in peer power. [Radio tests](../tests/diff/test_diff_radio_rx.py) split a packet at every
byte after its header, observe its delivery through the link manager and
retry blocked banks after releasing memory. They check the 96-byte stack
frame on the ROM copy of both a start and a continuation. The receive
loop [matches the original](verification.md#factory-image-identity) in
the SDK layout build. A reentrant drain preserves the busy latch
without sampling either bank. With
`SI_RAM_ORDER=1`, the tests also compare individual reads and writes across
the two links, LMP connections, exchange RAM, ACL buffers and quotas.
Separate cases exercise receive status, supervision time, oscillator
feedback and power requests.

[ACL reception](../bluetooth/acl_receive.c) retains the first fragment until
the L2CAP length is met. A new start replaces it. An oversized continuation
discards both buffers. Ready packets carry an HCI header in the last four
bytes of the receive descriptor. [Tests](../tests/diff/test_diff_acl_receive.py) check
the packet pointer, payload, queue links and the separate audio owner.
[Disconnect](../bluetooth/lmp_release.c) can release timers and synchronous
resources while a host packet still holds up the final radio release.
[Two-link tests](../tests/diff/test_diff_radio_link.py) check both shared and independent
transmit descriptors and restore the remaining link's receive quota.

The [synchronous request decoder](../bluetooth/lmp_voice.c) checks the
receive packet type against local feature bits. Counteroffers reuse
the voice record and retain its twin address. The two rates may differ.
Only the receive rate is checked here. After sending a rejection the
decoder looks up the voice record again before marking the failure. The
[responder](../bluetooth/lmp_slave.c) limits the eSCO retransmission window
to two slots for EV3. Other receive types allow six slots on one link
and four on multiple active non-TWS links. [Negotiation tests](../tests/diff/test_diff_lmp_voice.py)
check both counteroffers, their replies and the controller mailbox.

[Voice setup](../bluetooth/voice.c) allocates two pairs of DMA buffers,
programs packet types and lengths, and arms the first anchor. The
[emulated timer](../tests/diff/test_diff_voice.py) drives the [periodic handler](../bluetooth/voice_packet.c)
through the clock interrupt. Tests compare packet lengths, the receive
status, CVSD and mSBC silence, alternating DMA banks, queue trimming and
[retry scheduling](../bluetooth/voice_schedule.c) with one and two links.
Presence of these routines does not establish a product audio feature.

[Radio test modes](../bluetooth/radio_test.c) use four packet limit tables.
The lookup falls back to the last entry of the selected group. The
[factory command](../bluetooth/radio_fcc.c) reads all six parameter bytes
before updating the test link. The
[factory command tests](../tests/diff/test_diff_radio_test.py) compare both DMA banks,
the synthesizer configuration and the register sequence for all nine
packet choices. All radio ports are simulated.

## Classic radio timing

Classic [exchange memory](../bluetooth/exchange.h) starts at `0x8d54`. Sixteen
schedule words select one of three 180-byte frames. Each active link owns
two 1 KiB receive banks. Frame pointers in the schedule and DMA descriptors
are offsets from the programmed exchange base. The first limit check in
`radio_frame_select` samples the live base. Only an offset of 2048 or more
triggers a second read before the assertion. The stock branches at
`0x1e241d0` and `0x1e241da` distinguish a transient offset from a persistent
fault. Each of the 16 slot writes takes a fresh sample. The [exchange tests](../tests/diff/test_diff_exchange.py)
check frame ownership through release, frequency order, gain limits, and
the slot mask the controller restores after an LE reservation.

[Adaptive frequency hopping](../bluetooth/afh.c) maps up to three active
frames to hardware channel banks. The remapping table lists enabled even
channels first, followed by odd channels. The mask registers retain the
original bit order. [Tests](../tests/diff/test_diff_afh.py) compare register writes,
sniff timing, clock rollover and the slot interrupt that installs the map.
The [receiver](../bluetooth/radio_sync.c) adjusts the slot offset when a
packet moves across a slot boundary.

The [Classic clock interrupt](../bluetooth/classic_clock.c) checks link
supervision before dispatching the eight hardware timers. The radio raises
transmit power after 1,000 clock ticks without a packet. Sniff mode adds
6,400 ticks of grace to the timeout. [IRQ 28 tests](../tests/diff/test_diff_classic_clock.py)
follow delivery to the controller task and check the low bit of the callback
pointer that marks a timer for release.

The [Classic sleep client](../bluetooth/classic_sleep.c) uses wrap-aware
ordering but an absolute difference for the sleep budget. Wakeup backs
the fractional clock off by one microsecond at phases 311 and 624.
[Power tests](../tests/diff/test_diff_classic_sleep.py) cover each phase boundary,
the interrupt handshake and overdue timers on both sides of a 16-bit wrap.
The linker merges the file mode `"r"` with the suffix of the sleep
client name `"edr"`. The match report counts the four bytes only once.

## TWS channels

The [BR23 channel numbers](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/include_lib/btctrler/classic/tws_event.h)
identify a [ten-entry registry](../reconstruction/tws_channels.ld) after
the Classic link manager. Each module registers its own callbacks.
The [BR23 linker](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/include_lib/btctrler/btctler_lib_text.ld)
collects numbered slots in ascending order. In that revision's
`cpu/br23/liba/btctrler.a`, `tws_sync_call.c.o` and `local_media_sync.c.o`
register IDs 9 and 12 in the same `.tws_sync_channel.9` section.
This explains why local media precedes ID 10 in SI. The key handler
in `tws_event.c.o` registers for event type 1 in `.sys_event.4.handler`. Tests resolve the
original pointers to symbols and check all six callback slots per channel.
The layout link reproduces the entire 280-byte table, including null
entries and shared callbacks. The [audio tests](../tests/diff/test_diff_tws.py) also
check the arguments passed between callbacks. Media events 51 and 52
forward a pointer to the packet sequence byte, while event 53 acknowledges
the queue with an empty request.
The [key channel](../bluetooth/tws_keys.c) alternates two 16-byte banks and
suppresses repeated sequence numbers. With interrupts masked, it copies
the selected bank using the count sampled before marking the sequence
as sent. After unlocking it reads the length of that same bank again.
The [tests](../tests/diff/test_diff_tws.py) switch banks immediately on return from
unlock and check the copied bytes and reported length separately.
On receive, the original advances by two bytes for every eight bytes
counted. The test checks the resulting actions in the system event queue. The
[SBC channel](../bluetooth/tws_sbc.c) retains a message until acknowledgement.
Tests invoke these callbacks directly. Their presence does not establish
that this gamepad uses a TWS peer.

[Link synchronization](../bluetooth/tws_link.c) snapshots a 44-byte record.
It suppresses unchanged state until a refresh and uses a separate countdown
for eSCO. Tests check both repetition rules, the map and exchange-memory
updates, and handling of power and slot requests. The sender always clears
the optional clock offset. The [clock tests](../tests/diff/test_diff_tws.py) also
supply a nonzero offset on receive. The handler reads a frame pointer at
the offset of `RadioLink.frame` from zero, inside RAM code at `0xe4`.
The emulator supplies three halfwords at that pointer to check clock and
phase adjustments across a slot boundary. The code bytes stay intact.

[Link manager synchronization](../bluetooth/tws_lmp.c) transfers 48 bytes
from the connection, preserving any active eSCO state. A four-byte
message starts a slot timer instead. The IRQ wakes the initiator or
posts a detach event for the peer, then drains pending receive packets.
The separate AFH channel has empty callbacks in this image.

[Power balance](../bluetooth/tws_power.c) takes five consecutive high readings
to change state. The sender responds to a peer or a thousand empty polls.
The [synchronous call channel](../bluetooth/tws_call.c) rejects repeats in an
eight-sequence window. The board links no callbacks into its registry.
The tests exercise history and reset only, without scheduling a callback.

The [data channel](../bluetooth/tws_data.c) announces queued packets by
length, clock and sequence. A request can list up to eleven missing clocks.
At twelve it carries the count alone. A count of 255 flushes one audio
channel. Differential tests also check the eight-poll stall counter and
the 2, 4 and 5 KiB thresholds for switching between queues.

The [reply handler](../bluetooth/tws_transfer.c) records missing clocks before
[fragmenting retransmissions](../bluetooth/tws_transmit.c). Each packet holds
up to 679 bytes including headers. A single clock takes eight bytes from
the first fragment, reducing its payload from 647 to 639 bytes. The two
reserved bytes in the clock list keep their previous values when the pool
reuses a packet. The [tests](../tests/diff/test_diff_tws_data.py) reassemble 1,540 bytes,
check a one-byte continuation and [completion order](../bluetooth/tws_complete.c),
and exercise exhaustion of the transmit pool.

The peer link is absent here. With P33 code intact, the receive tests
exercise acknowledgements when the transmit pool is full and inspect the
first fragment after `transmit_shrink`, before the queue insertion.
A separate test takes a complete descriptor at this boundary, puts it
on a consumer list in free RAM and calls the normal completion handler.
It checks the receive notification, the order of the returned packets
and both links before returning the descriptor to the pool. It also
watches for writes through a null list pointer. With three transmitted packets,
the first continuation callback produces the next fragment. Another
reply arrives while that packet is in flight. The second continuation
must leave the already copied packet alone. The last callback returns
the remaining completed packet and retains a later arrival. This models the
handoff to a consumer without sending anything to a peer.

Three isolated tests also exercise the transfer queue. Controller startup runs
`p33_read` first. Then each fixture places a queue at the offset of
`RadioLink.user` from zero, replacing eight bytes of that routine at
RAM address `0xf8` in its emulator. No P33 reads run after that change.
The report separates the additional coverage of these three tests.
Both firmware files stay unchanged. These tests do not establish a
working TWS radio on the board.

The [local media queue](../bluetooth/tws_media.c) allows three outstanding
frames. An acknowledgement covers every queued frame. In this build the
transmit path passes a null radio link. The resulting release of a fresh
packet writes through two zero list links into the first eight bytes of
RAM. The completion handler also posts to a missing `tws` task. Tests
check both effects in isolated emulator memory. The board does not set
up the TWS transmit pool in the controller startup test.
