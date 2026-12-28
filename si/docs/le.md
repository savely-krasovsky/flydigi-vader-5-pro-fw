# Bluetooth Low Energy

[SI 3.6.0.5](../README.md)

## Radio slots

The [radio](../bluetooth/le_radio.c) addresses its 17 anchor words through
a command port. A PI32v2 `csync` separates the write data from its
command or the read command from its result. Each [frame](../bluetooth/le_radio.h)
holds two transmit banks in field order. Empty packets update the header
and retain the previous DMA offset. The [radio tests](../tests/diff/test_diff_le.py)
compare both slots, port access order, held priorities and bank selection
against the factory image. They exercise the register interface without
simulating over-the-air timing.

The controller stores its active slot count immediately after the 0x2140
bytes of DMA memory. All eight instance flags are visible to the radio.
Only the first two have backing slots on this board. The RX and TX
pools reserve 2,492 and 4,756 bytes, including the two list heads and
the free block header. Their byte budgets fit eight and sixteen packets
before the allocator rounds each block up to a word. This leaves room
for seven 255-byte RX buffers plus a 248-byte tail, and fifteen 251-byte
TX payloads plus a 236-byte tail. The [slot tests](../tests/diff/test_diff_le.py)
fill both pools together and check that release restores both capacities.

[Slot setup](../bluetooth/le_slot.c)
writes advertising defaults to the two DMA banks in halfword order.
Classic and LE use the same [transmit tables](../bluetooth/radio_frame.c)
and Q20 oscillator correction. The [slot comparison](../tests/diff/test_diff_le.py)
checks both banks and the upper limit on the transmit index.
The [scheduler](../bluetooth/le_scheduler.c) reserves the earliest deadline
using the highest priority across both slots. A held slot needs a lead
of 3 through 13 slots after the guard interval. The
[scheduling tests](../tests/diff/test_diff_le_schedule.py) check those bounds, a clock
reload during sampling and the alternation of scanning and initiating.
[Slot teardown](../bluetooth/le_slot_release.c) resumes a suspended scan
or initiator after releasing its peer. The [event IRQ](../bluetooth/le_event_irq.c)
shares a receive window adjustment between slots. A missed peripheral
event advances the window by 100 µs and extends it on both sides.
Tests cover the signed phase boundaries and the refusal to advance
when the carry would consume the remaining clock. The 920-byte handler
matches the factory image. The [IRQ test](../tests/diff/test_diff_le_schedule.py)
checks that an extended slot skips legacy completion and that a callback
can rebind a slot before the new priority is applied. The [link
test](../tests/diff/test_diff_le_link.py) changes the live counter at wraparound. Both
the immediate and deferred queues use the event number passed to the callback.
[Shutdown](../tests/diff/test_diff_le_worker.py) requires both DMA pools. It clears
transmit first and reloads the receive pointer after that call.

## Radio commands and channels

The [radio command handler](../bluetooth/le_control.c) updates the live
connection options in four writes. For an initiating slot it programs the
instant before clearing the software flag, then checks the radio state
again. The [control tests](../tests/diff/test_diff_le.py) trace the writes, rebind the
slot during the last parameter read, and change the state at the instant
call. Commands 12 and 14 return without consuming arguments because the
controller does not enable LE privacy. BR23's `le_hw_ioctrl` identifies
command 20 as `__set_rf_debug`. Its index occupies the low halfword of
a PI32v2 argument slot. The test replaces the argument at the enable
register read and checks that the original value reaches the trigger.
Both versions read the argument word before the enable register and
narrow it to 16 bits when the trigger is enabled.

The [channel tables](../bluetooth/le_timing.c) use offsets from 2402 MHz.
Both tables end with the three advertising frequencies. Data channels
skip 2426 MHz, which belongs to advertising channel 38. The [timing
tests](../tests/diff/test_diff_le.py) compare both tables, the peer address comparator
and signed 625 µs periods. The [connection scheduler](../bluetooth/le_period.c)
chooses the window after the 11-bit advertising clock rolls over.
At clock 2047 the unsigned remaining count wraps and the scheduler
skips a window. Tests exercise that case and the 424-bit reload threshold.
[Receive tests](../tests/diff/test_diff_le_adv.py) exhaust
the packet pool and retry each bank. For a connected slot a free bank
still needs service when allocation fails. It keeps the old DMA offset
and the processor retains ownership until a buffer is available.
The [receive IRQ](../bluetooth/le_rx.c) handles advertising differently.
It processes the bank opposite the current toggle and clears its DMA
offset on allocation failure. The completed packet still reaches the
receive queue. [IRQ tests](../tests/diff/test_diff_le_rx.py) exhaust each bank and
verify this handoff. Both TX and RX tests compare the complete DMA
register sequence including the temporary buffer addresses.

## Transmission and advertising

Both [control](../bluetooth/le_submit.c) and [data](../bluetooth/le_tx.c)
transmission build the same [packet header](../bluetooth/le_submit.h).
The length limit is checked before allocation. If the transmit pool is
full, the firmware still writes the callback, header and length to RAM
offsets 8 through 14 before asserting. The SDK's `RF_ble.o` LLVM IR
contains the Jieli `allow-nullptr-deref` attribute. The corresponding
`-fallow-pointer-null` option on the two submitters preserves this
address-zero access on the BR23. An isolated [emulator test](../tests/diff/test_diff_le.py)
exhausts the pool and checks the seven bytes at assertion entry.

The [TX service](../bluetooth/le_tx.c) reads the bank toggle and both empty
flags twice under the transmit lock. It accepts the second snapshot when
the toggle changes alone, with the first empty flag, or with both flags.
The controller services the selected bank first, then its peer. A scripted
frame exercises all 64 transitions and checks the order of reads, refresh
calls and lock changes. The RF code section follows the SDK's `RF_ble.o`.
PI32v2 keeps the status dispatch in that section. The ordinary text
section produces a separate lookup table.

The radio and link layer use different entry points to [allocate](../bluetooth/le_alloc.c)
and [release](../bluetooth/le_release.c) objects on the same system heap.
[Link tests](../tests/diff/test_diff_le_link.py) write a pattern through the radio
interface, return the block, then check that the link layer reuses the
address and clears the payload. Both emulated CPUs reach the controller
assertion loop when the heap rejects a marked size.

The [LE advertiser](../bluetooth/le_adv_command.c) handles HCI commands 0x2006 and
0x2008 through 0x200a. The 15-byte HCI parameter record has no tail
padding. [Local address selection](../bluetooth/le_adv_schedule.c) stores
the kind before looking up the address. An unknown kind leaves the six
address bytes alone. For [directed advertisements](../bluetooth/le_adv_address.c)
the identity kinds 2 and 3 also override the peer kind. Two short calls
connect the scheduler to the local address helpers. Scheduling passes each
32-byte record by value. PI32v2 copies it 60 bytes below the entry stack
pointer and passes the copy's address. Live updates pass the host buffer
directly. The [controller](../bluetooth/le_control.c) reads the common pointer
slot for both forms. The tests check both addresses, modify the response
during the first command and inspect all eight channel masks at the radio
boundary.
All five defined modes feed the same [radio scheduler](../bluetooth/le_adv_radio.c).
The PDU builder writes the low bit of the address kind into TxAdd.
Only directed packets also replace RxAdd. The [packet tests](../tests/diff/test_diff_le_adv.py)
start with a nonzero header and exercise all four local and peer address
kinds, including both identity variants. Two transmit banks carry either
an advertisement and a scan response or two directed advertisements.
[Tests](../tests/diff/test_diff_le_adv.py) follow high duty cycle directed advertising
through the timer task, cancellation, slot release and LE Connection
Complete with status 0x3c after 128 ticks. Tests use valid HCI modes and
payload lengths.

## Peripheral and receive paths

The [peripheral](../bluetooth/le_peripheral.c) receives scan and connection
requests. The [accept list](../bluetooth/le_config.c) is queried separately
for scan requests (policy bit 0) and connections (bit 1). The filter
asserts on other PDU types before clearing the last decision. The RX
callback skips filtering for those types. A matching connection keeps
the advertising slot, switches to link callbacks and schedules a six-event
deadline. During the
[handoff](../bluetooth/le_connection.c) the controller releases the sender
before claiming the lowest free handle. The [link tests](../tests/diff/test_diff_le_link.py)
exercise the filter policies, all eight sleep clock accuracy classes,
all 16 handles, exhaustion, data length negotiation and release. A separate
[advertising test](../tests/diff/test_diff_le_adv.py) clears the context in a release
hook and checks the resulting stores to PI32 RAM at zero. This isolates
the order of the pointer check without requiring a live race.

Starting with a zero count byte at `0xefce`, the factory worker writes 255
on registration and 254 on teardown. The list and bitmap still reflect
ownership. The same sequence occurs when starting from the registered
link layer and delivering the request through IRQ 38.

The [receive interrupt](../bluetooth/le_rx.c) replaces each completed DMA
buffer before delivering the old packet to the active radio callbacks.
It returns the unused portion to the packet pool. [IRQ 38 tests](../tests/diff/test_diff_le_rx.py)
drive scan requests, connection setup and both receive banks through RTI.
The BR23 frame counter goes to offset 12 of the receive descriptor. The
payload starts at offset 25. These differ from the public SDK layout.
The RF section spans the anchor helpers, event handling and RX completion.
The last instruction in RX completion branches back to `le_hold`.
Packet trimming rounds the requested size up to a word. It asserts when
the request reaches the entire block size and returns a null pointer when
only the 24-byte header would overlap. The RX handler asserts on that
null result. Tests exercise both failures and the strict split boundary
using seven allocation sizes from the controller pool.

The [Central receive path](../bluetooth/le_link.c) delivers ACL packets with
LLID 1 or 2. The BR23 SDK gates LLID 3 on Central control support. SI omits
that handler, represented by a disabled delivery callback in the controller
configuration. The [Peripheral handler](../bluetooth/le_receive.c) processes
control PDUs independently. The [receive tests](../tests/diff/test_diff_le.py) exercise
all four LLIDs with the other header bits both clear and set.

[One-shot callbacks](../bluetooth/le_watchdog.c) run at a radio event or wait
for the worker. [Link teardown](../bluetooth/le_close.c) discards pending
receive callbacks, both event queues and outstanding ACL records in that
order. The controller saves each successor before detaching and freeing
the current entry. The [link tests](../tests/diff/test_diff_le_link.py) close a link
with three pending entries in each queue.

## Link-layer worker

[LE startup](../bluetooth/le_config.c) clears the accept and resolving lists,
initializes a 512-byte event pool and registers the link-layer worker.
The four halfwords at `0x4dfc` hold two pairs of transmit limits. Write
Suggested Default Data Length stores the requested octets and time without
changing the pair used for new links. On reset the controller substitutes
the supported maximum for each zero field and caps the two values at
251 bytes and 2120 microseconds.

The [link-layer worker](../bluetooth/le_worker.c) drains one queued HCI event
per pass and one received packet per active slot. It checks the advertiser
before the links. The two RX-empty queries have separate result words, 56 and
60 bytes below the entry stack pointer. For each link the worker samples the
interrupt's 16-bit event counter once after delivery. An action can advance
the live counter without changing which later actions run in that pass.
Only distances 1 through `0x7ffe` modulo 65536 are still in the future.

A host ACL write can span multiple radio fragments. The worker reports a
completed packet only after the last fragment has been acknowledged.
In the [worker tests](../tests/diff/test_diff_le_worker.py),
a 62-byte write and a 9-byte write occupy four fragments at the initial
27-byte limit. The first two acknowledgements produce no HCI event. The
next two produce a single event with a count of two.

## Host and radio on the scheduler

The [scheduled host test](../tests/diff/test_diff_hci_host.py) boots mode 20, raises
IRQ 38 with a `CONNECT_IND` and follows ATT requests through the real
`btctrler` and `btstack` queues. Both images advertise an ATT MTU of 23
for this profile. A Read By Type request for handles 22–40 still returns
all six characteristic declarations in one 44-byte ATT response. The
48-byte L2CAP packet occupies two radio fragments of 27 and 21 bytes.
The test acknowledges them separately and checks for one HCI completion.
After data length negotiation the peer accepts 100 bytes and sends up
to 70. The same response then fits in one transmit bank. Feature, version
and length replies wait on the control queue until the next radio IRQ.
Their acknowledgements release the DMA buffers without returning ACL
credits to the host.

A UART subscription puts the host to sleep for one tick between the
Write Response and the parameter update. Completing both TX banks
reports two packets. The simulated Central declines the requested interval
on signaling CID 5. The same version query is silent before subscription
and produces a notification afterward. Motor writes reach the two
`CompanionFeedback` bytes read by [Main](../../main/display/board_client.c)
over SPI. The model supplies DMA data and completion flags at user-task
boundaries. It does not simulate radio propagation or verify on-air timing.

In direct mode, the mode status and four input notifications occupy
all five credits. Two packets are in the DMA banks and three in the
software queue. The user task processes another Main sample before
the host returns the first two credits. The following frame sends
that sample and then reports the mode change. Tests check the order
and contents of both banks, the queue and the completion events.

After a peer termination the host sends the four advertising commands
again. A [second peer](../tests/hid_peer.py) gets the same connection handle.
It enumerates seven services and 16 characteristics, reads the 196-byte
HID Report Map in nine transfers and finds the UART subscription handle
from its UUID and descriptors. The exchange wraps both task queues. One
ACL message spans the last two words and the first word of the host ring.
The test checks those words against the packet pointer and byte count.
The host clears notification state while retaining the parameter request, so
another subscription waits one tick and sends no duplicate update. The
test then ends the link between two fragment acknowledgements and checks
that the remaining TX buffer is released exactly once.

## Completion and control procedures

[LE completion events](../bluetooth/le_event.c) take the peer status from
different bytes for ordinary and extended rejections. A missing response
maps to status `0x22` for encryption and key refresh. The connection update
and remote feature handlers assert on that result. [Event tests](../tests/diff/test_diff_le.py)
exercise both event masks, the assertion paths and the six-address local
array on connection failure. BR23 writes only the first address.

There are two routes into the [LE commands](../bluetooth/le_command.c).
The HCI transport carries a packed byte stream. The native dispatcher
passes the opcode, parameter pointer and length, even though this build
ignores the length in the LE handler. The handler shares register allocation
with `bt_read16`, keeping the status live over channel and handle reads.
A controller task message of type `0x400006` contains word arguments and
sometimes a pointer. Advertising changes on this route use independent
15-, 32- and 32-byte copies and produce no HCI completion. The [mailbox
tests](../tests/diff/test_diff_le_worker.py) observe the packed arguments before link
control. A key reply carries an 18-byte record, a rejection just the two-byte
handle. Both completions reload that handle after the call.
The [link command tables](../bluetooth/le_link_command.c) describe procedures
as a sequence of outgoing packets, peer responses and transmit notifications.
HCI sends packed handles, while the mailbox supplies two aligned halfwords
for the hold command. The [procedure tests](../tests/diff/test_diff_le_procedure.py) check
both layouts, the five-slot queue, 40-second response timer, role and state
assertions and completion events. [Host reset](../bluetooth/le_host.c) closes
active links before removing the worker and restarting the link layer.
The short branch from reset back to startup spans the link commands,
advertising configuration and ACL transmit path.

The [procedure dispatcher](../bluetooth/le_pdu.c) uses two short calls
to look up the pending handle. Feature requests and key replies use
halfword loads from offsets 88 and 118 in the controller state.
The saved length request starts at byte 141 and its three words are
packed. The dispatcher advances the original link's queued step even
when the saved handle no longer names a link. Tests check both roles
and a stale handle with the same low byte as the live one.

[Response handling](../bluetooth/le_procedure.c) distinguishes a plain
rejection from an unknown command and an extended rejection. The latter
two responses rewind the step before matching the opcode. A mismatch
keeps the earlier step, running timer and radio gates in place. Completion
uses a short call to the refresh event handler. Both parameter and channel
changes snapshot the event instant before issuing the radio command.
Tests replace it inside that call and verify that the callbacks still
receive the original values, including the unsigned wrap at zero.

The two control PDU entry points have different fixed argument counts.
Both size the fields first and restart the argument list only when
encoding a payload. The 48-byte buffer includes the opcode. The tests
capture all five radio submit arguments and verify that a 48-byte
payload reaches the assertion before overwriting the previous packet.
[ACL reception](../bluetooth/le_link.c) writes a four-byte host header
into the receive descriptor. Only the continuation and first fragment
identifiers set the high byte of the handle. The dispatcher skips the
other two values, and the tests exercise the delivery function directly
to check that it preserves that byte.

The [peripheral packet handler](../bluetooth/le_receive.c) schedules changes to
the connection parameters and channel map for the event preceding the instant.
An instant of zero must therefore match event 65535. The handler reads the
current event after decoding the instant. It retains the previous interval
before parsing a connection update but samples the old receive window after
the last parameter. The [packet tests](../tests/diff/test_diff_le_packet.py) change these
fields at the read boundaries and verify both peripheral role checks around
the incoming request copies.

## Sleep deadlines

An [LE sleep client](../bluetooth/le_sleep.c) can veto sleep if an event is
pending or a link update is imminent. The [deadline calculation](../bluetooth/le_deadline.c)
limits skipped events to leave two events before an upcoming update.
The client requests a four-slot margin of 625 µs per slot and samples
the deadline again after the radio stops. On resume the
[shared radio clock](../bluetooth/radio_sleep.c)
corrects the elapsed time using the RC calibration and the 12 MHz phase
counter. The LE port takes a signed slot adjustment and a separate
fractional remainder. The [sleep comparison](../tests/diff/test_diff_le_sleep.py) calls
the operations through a registered client and compares the complete
register trace, including countdown rollover, latency, channel hopping
and the 16-bit event counter. Hardware acknowledgements come from the test.
