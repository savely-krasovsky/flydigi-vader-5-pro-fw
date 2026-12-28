# Radio startup and controller interfaces

[SI 3.6.0.5](../README.md)

## PLL and receive calibration

The [PLL tables](../bluetooth/radio_pll.c) use a 48 MHz reference.
The compiler evaluates the divider for each 1 MHz channel, including
rounding to 24 fractional bits. Both constant arrays have 83 entries.
The radio consumes 81 triples of control, divider and settling time in
RAM. [Differential tests](../tests/diff/test_diff_radio_pll.py) vary the analog trim
record and bank thresholds and restore all channels after carrier mode.
The [bank scan](../bluetooth/radio_scan.c) samples the center, low and high
banks of each group three times apiece. It uses the high bank of the first
group with a lock transition, falling back to bank 15. The sweep reloads
the selected bank at offset 55 before each of its 31 fine steps. A constant
low indication takes both endpoints to tuning code 167. With no indication
the upper endpoint reaches 167 and the lower one stays at 74. Tests check
both paths, the thresholds and the instruction intervals between bank
writes. Physical RF output is untested.

The pinned BR23 library uses a different [radio configuration](../bluetooth/radio_config.h).
Its `analog.o` expects the delay scale at offset 10 and bank limits at 22.
SI reads them at 11 and 24. The gain controller also differs. SI sets the
top two divider bits to `10` and writes `0xf0088` before enabling AGC.
The SDK's `btagc.o` clears both bits and writes `0xf0000` instead.
The SI gain program streams 64 rows in descending order. Each pair of
word writes takes adjacent PI32 instructions and starts seven instructions
after the preceding pair. These intervals describe the emulator trace,
without inferring the RF hardware's clock timing.

[Radio startup](../bluetooth/radio_start.c) reads oscillator record 110 and
the twenty-byte I/Q trim record 93. With a valid CRC, the test follows
startup from the first clock selection to the status pins. It checks
all 128 data writes to the [gain controller](../bluetooth/agc.c) in reverse
entry order, the analog power limits and the selected PLL bank. A short
read or a bad CRC starts a fresh measurement. The [transmit DC sweep](../bluetooth/radio_tx_dc.c)
tests 200 offsets on Q, then I, and repeats both passes from the first
pair of winning offsets. [Transmit I/Q](../bluetooth/radio_tx_iq.c) then
scans 60 amplitudes and 60 phase corrections. It divides the larger
amplitude by the smaller one before scaling the ratio by ten.

For [receive DC](../bluetooth/radio_dc.c), the ADC discards ten captures.
The controller filters 63 of each 64 DMA words in reverse order and
adjusts each channel until convergence or the 2,002-attempt limit.
[Receive I/Q](../bluetooth/radio_rx_iq.c) rereads the final sample after
ten conversions at each amplitude. The phase sweep uses the signed
mean of ten samples, with the sum wrapping to 32 bits.

[Cold-start tests](../tests/diff/test_diff_radio_measure.py) provide synthetic data,
exercise the timeout and compare the DMA destination, trim record and
CRC. They check the PI32 instruction counts between conversions inside
each sweep and between ADC captures. The transition from transmit
amplitude to phase still takes one more instruction than the original.
The full startup routine remains open in the byte comparison.

## Packet memory

The [packet allocator](../system/buffer.c) stores a pool header and the
free list in the supplied memory. It scans forward from the last allocation
and keeps the best fit on wrap. Reading a queued packet clears its channel
bit. Only the last release unlinks it and coalesces the adjacent free blocks.
The [differential test](../tests/diff/test_diff_buffer.py) compares all pool memory,
including the headers and bytes left over from previous allocations.

The controller's [packet formatter](../bluetooth/format.c) packs little-endian
integers, connection handles, addresses and byte strings. Both profiles
reproduce the 224-byte size routine and 346-byte encoder from C. The
functions correspond to BR23 `__vsprintf_len` and `__vsprintf`, which use
a binary descriptor language. A `bNN` list resets the size accumulator,
even when the encoder has already written fields.

All controller descriptors are firmware constants. A block (`B`) requires
a length from `L` or `l`. The latter also emits the low length byte.
The CSR Harmony reply uses `LB` to echo its payload. The host command
encoder in [hci.c](../bluetooth/hci.c) has a separate format in which `B`
denotes a Bluetooth address. [Formatter tests](../tests/diff/test_diff_bluetooth.py)
check length and payload separately, including intervening fields.

The [controller packet pool](../bluetooth/packet_pool.c) has two circular
lists. Packets remain in the queue after a consumer claims them. A second
push makes a packet available again at its original position. Releasing
it unlinks the packet, returns its extent to a sorted free list and joins
adjacent extents. Differential tests compare the entire pool at all four
starting alignments, including the guards and the free block headers.

The allocator, deallocator and DMA wrappers form one short-call group.
BR23 `lbuf.o` confirms the list operations. The SI variant adds guard
words on both sides of each header, making a free header 20 bytes and a
live header 24 bytes. Detaching a block leaves its own links intact so a
coalescing walk can continue from the removed block. As in BR23
`hw_dma.o`, only the selected direction needs an initialized pool. The
[DMA queue tests](../tests/diff/test_diff_le.py) check both missing-pool assertions
and successful allocation in the opposite direction.

## Controller queues and startup

In the [BR23 archive](building.md#include-the-br23-bluetooth-libraries),
`hci_controller.o` reserves 2,560 bytes for `pHci_buffer_static` and passes
512 to `lbuf_init_btctrler`. The same allocation in the [SI controller](../bluetooth/controller.c)
places the LE layer immediately after the buffer at `0xefac`. The
[HCI tests](../tests/diff/test_diff_hci.py) fill the remaining 2,048 bytes with a
pattern and check that startup and command traffic leave it intact in both
the factory and reconstructed images.

The [controller mailbox](../bluetooth/controller_mail.c) stages a
[link event](../bluetooth/link_event.c)
48 bytes below the caller's stack pointer. The link and three arguments
precede a copy of the PI32v2 argument cursor. A fourth argument reuses that
slot once the cursor has been closed. [Mailbox tests](../tests/diff/test_diff_hci.py)
prefill all five words and verify the payload and unused slots. They also
block a sender on the full 512-byte mailbox, compare both complete task
control blocks and follow all three attempts to post the same message.
Each failed attempt delays the sender by two ticks. Interrupts and the
controller itself return immediately when a link event cannot be queued.

[Controller startup](../tests/diff/test_diff_classic_start.py) runs from transport
initialization through the first mailbox wait. It compares the HCI and LE
workers, Classic and LE packet pools, voice bank offsets, timer reset and
power registration. It also delivers IRQ 28 using the installed vector.
The [receive tests](../tests/diff/test_diff_classic_irq.py) deliver IRQ 27 separately.
A second startup test enters the [controller task](../bluetooth/controller_task.c)
before radio calibration, then [delivers queued messages](../tests/diff/test_diff_controller_task.py)
to acknowledge startup, run both workers and start and stop LE advertising.
The two update requests reach the same empty board callback. The test
also sends a scan command and opens an incoming Classic link through the
mailbox. The [radio event handler](../bluetooth/lmp_event.c) assigns handles
starting at 48. Each open publishes the selected handler before writing
the stage and step together at offset 40. This happens after any delay
to limit an existing peer. A name query uses a separate handler from the
two regular roles. [Event tests](../tests/diff/test_diff_lmp_event.py) cover slot limits,
role changes, power requests and the order of synchronous link events.
Classic and LE report completed packets using the same `1H2` descriptor.
The middle field is a connection handle. The tests check the descriptor
at the HCI call as well as the packet, since `122` encodes identical bytes.
For voice modes 0 and 1 the controller asserts after programming the DMA
banks. The tests compare both machines at entry to the assertion handler.

## Vendor commands and device ports

The Classic and LE vendor commands share the [RF offset group](../bluetooth/radio_offset.c).
LE reads the four offset bytes before checking calibration and samples the
save flag afterwards. With the flag set, the controller writes the old offset
to record 110 before applying the delta.
The [word reader](../driver/random.c) copies up to four low bytes per
hardware sample and delays for ten iterations even after the last word.
[Port tests](../tests/diff/test_diff_bluetooth.py) vary the sample after each delay,
check the corresponding output prefix and verify the adjacent bytes for
every eight-bit length, including zero.

The tests model the random number and block cipher ports and the radio's DMA
completion flags. They do not establish over-the-air interoperability.

The [controller port](../bluetooth/controller_port.c) bridges the Bluetooth
controller to the kernel timers, packet pool and power manager. A short
call from registration to the sleep hook places both ends of this group
in one code section. Registration rearms the sleep timer with interrupts
masked, then restores the caller's mask before allocating a client. The
[power test](../tests/diff/test_diff_sleep.py) checks both nested and ordinary calls
when allocation fails.
