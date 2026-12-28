# USB device

[SI 3.6.0.5](../README.md)

## Control transfers and interrupt handling

[Control transfers](../usb/control.c) stage the smaller of the request length
and the available data. A shorter reply schedules a final status write
after the data packets. [Tests](../tests/diff/test_diff_usb.py) check EP0 status,
busy retries, DMA counts and the registration boundary for the five
interface slots. [HID report descriptors](../usb/reports.c) are exposed
at indices zero and three. The report tests compare both byte streams
and parse the HID items to check the 112-bit XInput payload and seven
Switch report IDs with 63 bytes of payload each.

[USB IRQ tests](../tests/diff/test_diff_usb_irq.py) deliver IRQ 9 through the PI32v2
interrupt controller, including register saves and RTI. A host model
enumerates each of modes 10, 11, 12 and 18 using the control DMA buffer.
It verifies the VID/PID and UTF-16 product string, deferred address,
configuration length, report descriptor packets and both control and
interrupt OUT paths. Bus tests vary the enabled and pending masks
independently. Reset requests and scheduler delays are recorded by hooks.
When a callback selects another workspace, the IRQ keeps its original
device pointer but reads the new setup request and interface table.
GET_CONFIGURATION reads the original device state. SET_CONFIGURATION
validates and updates the selected port. A setup filter can also change
the EP0 phase before passing a request to the generic handler. Tests
distinguish requests which keep the filter's choice from explicit stalls.
Any nonzero filter result, even 0x100, bypasses the generic handler.
In that case SET_ADDRESS can use an immediate address supplied by the filter.
For SET_ADDRESS with a nonzero index or length, the handler captures the
address before waiting for the stall handshake. A stepped test overwrites
the pending address as soon as that phase becomes visible and verifies
the original value in FADDR. The normal path samples the setup value
again after publishing the deferred address flag.
After shutdown a pending completion still carries the device offset
from the cleared workspace base. EP0 skips the disabled port.

## Port startup and device events

[Port initialization](../usb/mode.c) allocates 104 bytes of endpoint state
and 584 bytes for the control workspace as one heap block. The port tests
start with no workspace or interrupt vector. They exercise HID, mass
storage and both classes together, then verify that disconnect releases
the buffers. The original retains a second configuration builder when
switching from both classes to HID without clearing the table. The test
checks this transition as well as failure to allocate the port block.

[Device events](../usb/events.c) select SD slots and handle OTG slave
insertion and removal. Even the HID-only configuration starts the
[storage worker](../usb/mass_service.c). The wake callback is installed
only if the storage interface exists. The [event tests](../tests/diff/test_diff_usb_events.py)
check both a fresh HID connection and one that retains a storage interface.
On a fresh connection the tests post messages, run the worker on a
separate stack at the semaphore wait and verify the task is removed.
With a retained interface the dispatcher calls the shutdown service
twice, before and after port release. This test observes both calls at
the service boundary. It does not assume the worker can acknowledge a
second stop. The clock change is recorded at the driver boundary.

## Mass storage

The [mass storage task](../usb/scsi.c) has a 16-word inbox and uses a
[pair of 2 KiB banks](../usb/transfer.c).
[Tests](../tests/diff/test_diff_scsi.py) supply messages at the task wait boundary and
feed bulk packets through the EP1 DMA registers. The backing store is a
32-sector memory disk. Tests compare command status, contents, buffer
selection and media calls, including a final zero-length read. They
also replace the storage context during a USB or media operation and
check which context supplies the next bank and the status packet.
The task invalidates the old command signature before clearing the
rest of the request. READ(10) subtracts the size of the next batch
from the residue. WRITE(10) accounts for the current batch.
All command bytes are exercised, with the three service requests
stopping at a simulated reset.

The PI32v2 tests also step through changes to shared storage records.
They check that the task clears the ready bit before resetting the byte
count, then updates the transfer direction. They check the order of
status and error writes and all three sense bytes. WRITE(10) keeps its
task name published until the status and media error are visible.
An exhausted residue changes the status alone. A bulk timeout, offline
medium or short write also records a media error. If the
[sector buffer allocation](../usb/memory.c) fails, the storage context
can still exist. A [test](../tests/diff/test_diff_scsi.py) submits WRITE(10) in
that state with no medium. The worker consumes all eight OUT packets,
leaves low RAM and the previous buffer untouched, then reports failure.

The [bulk status path](../usb/status.c) writes a failed command status
before stalling the endpoint, then completes the status in the active
storage context. A zero-length REQUEST SENSE stalls first. Tests switch
the active context during the register write and verify both records.
An offline medium on the first READ(10) leaves the task name published.
WRITE(10) clears it after reporting the failure.

The capacity tests check separate result slots on the task stack.
The media driver supplies a sector count even in the tested error
case. READ CAPACITY sends that word unchanged on error. READ FORMAT
CAPACITIES still converts it to big-endian. A driver that leaves
the result unwritten is outside this test contract.

## Setup filter and HID reports

The [board setup filter](../usb/standard.c) shares a short call to the
[power register reader](../usb/power.c) during SET_CONFIGURATION. Requests
for EP0 pass through to the generic handler. Once configured, GET_STATUS
returns a zero word for EP1 IN or either direction of EP2. Both endpoint
feature requests stall. [Tests](../tests/diff/test_diff_setup.py) compare the phase,
payload and return value across endpoint numbers and enumeration states,
including setup indices with unrelated bits set.

The primary and secondary interfaces specialize the same
[HID setup dispatcher](../usb/hid_setup.h). Both entries match the original
code. Only the primary interface treats a 187-byte report request in
mode 12 as a probe and clears the mode hold. Its calls to the
[report selectors](../usb/report_select.c) use short branches.
[Tests](../tests/diff/test_diff_setup.py) cover standard, class and vendor requests
on both interfaces, including overlapping EP0 request and reply storage.
They check which fields are read again after the copy and resolve
registered callbacks by symbol. [SET_REPORT](../usb/features.c)
handles motor levels and peer records. Tests supply synthetic data
through the control DMA buffer.

The [EP2 OUT handler](../usb/receive.c) publishes two receive banks. The
first bank takes priority. A short transfer retains the old tail, and
even an empty transfer marks a bank ready. [Endpoint tests](../tests/diff/test_diff_hid.py)
supply OUT data in DMA memory, compare register accesses and capture
the IN packets for the Switch handshake, subcommands and color readback.
They also compare rumble requests in modes 10 and 11. The caller saves five
words above the 16-byte color record. The tests seed the stack and compare
both unused bytes in the write against the bytes left by the caller.
