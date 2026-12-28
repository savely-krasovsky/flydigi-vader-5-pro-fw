# Flash and records

[SI 3.6.0.5](../README.md)

## SPI0 and instruction fetch

The [serial flash driver](../driver/sfc.c) suspends instruction fetches from
external flash while changing the divider or releasing the port D pins.
The [shared RAM script](../reconstruction/ramcode.ld) keeps these
routines, P33 transactions and interrupt locks in internal RAM. Both
firmware links place the flash drivers and kernel below the first
initialized variable at `0x28de`. The [flash tests](../tests/flash.py) trace
every instruction while SFC is off and reject fetches outside internal RAM.

The [flash device](../driver/flash.c) derives capacity from the low byte of
the JEDEC ID. Opening the device checks the size of an optional SPI
overlay. The BR23 [linker bounds](../reconstruction/spi.ld) coincide at
the clock callback table because this board links SPI code earlier.
The [read path](../driver/flash_read.c) removes whitening on direct reads
below the mapped area and uses ordinary loads within the flash window.
The [page writer](../driver/flash_program.h) finishes the first page before
advancing in 256-byte steps. The [VM wrapper](../storage/vm_flash.c) returns
the requested length even if the device rejects a write past its limit.
The [NOR model](../tests/nor.py) tracks every page request, enforces page
boundaries and programs synthetic bytes by clearing bits only.

The [shared NOR boot](../tests/nor_boot.py) reconstructs the application
directory order and offsets from the 3.6.0.5 SDFILE headers. The model maps
physical offset `0x3000` at `0x1e00000`. The six 32-byte entries are
`app_area_head`, `app.bin`, `cfg_tool.bin`, `VM`, `PRCT` and `BTIF`.
The program and defaults use relative offsets. VM, protection and BTIF
use absolute flash offsets. The loader parameters, directory checksums,
configuration and writable records are synthetic. Execution starts at the
application reset vector without running a bootloader.

| Region | NOR start | End (exclusive) |
| --- | --- | --- |
| Application directory | `0x3000` | `0x30c0` |
| Application including the RAM copy | `0x30c0` | `0x3841c` |
| Configuration defaults | `0x3841c` | `0x3878c` |
| Protected range (PRCT) | `0` | `0x39000` |
| Two VM banks | `0x7c000` | `0x7e000` |
| Bluetooth address sector (BTIF) | `0x7e000` | `0x7f000` |

The model checks the mounted addresses, flash window and sizes. It rejects
program or erase requests outside VM and BTIF and verifies all mapped bytes
outside these sectors after startup. It keeps the busy bit high for one
extra status read on each program operation and two on each erase. With an
erased store both images erase the VM sectors and program 38 bytes in four
commands. A fresh CPU restores the address and measured trim without another
write or erase. The [development test](building.md#offline-development-image)
also runs both starts with defaults following the linked program. These
checks leave physical loader support for other program sizes unverified.

During the first sector erase the model raises Timer 1. During the
address write it raises the ADC completion interrupt. Both arrive
while instruction fetch from NOR is suspended. The test follows
the status polls and verifies that each handler enters after flash
access resumes and the outer lock is released. Both handlers save the
address immediately following `STI` and publish their results before
the first input service.

## Update storage

The [update storage path](../storage/update_flash.c) processes 32-byte
directory entries and continues the image CRC across successive chunks.
The SDK header loop consumes one entry per call. Tests cover unaligned
buffers and word offsets on both sides of the 16-bit seed boundary.
The [update tests](../tests/diff/test_diff_update.py) compare erase addresses and sizes,
watchdog strobes and scheduler delays on a synthetic NOR device. They cover
page and sector prefixes, multiple full blocks and a partial last page.
An aligning sector yields if another complete sector remains, including
when the next operation erases a whole block. Aligned blocks and sectors
yield only between operations of the same size. A short final sector is
erased in pages, even when rounding would fill the sector. Tests compare
the operation and delay sequence for both NOR status values 0 and 9.

The BR23 HID configuration in `apps/hid/config/lib_update_config.c`
disables the UPDATE information channel. Its four erase diagnostics
follow the calls in `update.a` member `flash_fs_api.c.o`. They use the same
[conditional logger](../system/log.h) as HCI. Both channels are disabled
at link time, so their messages are absent from the image.

The [download task](../storage/update_task.c) receives start, write, verify and
commit messages. The [submitter](../storage/update.c) starts a [session](../storage/update_session.c)
and selects the other slot from the two [directory entries](../storage/update_directory.c).
The session captures the request before allocation and checks the caller's
current length again after task launch. Each write posts two unused words
from the sender's stack. The worker takes the bytes from the session buffer.
Tests vary those words and check the resulting write. The sender waits for a
semaphore and the host polls a separate acknowledgement. The original posts the
semaphore twice on an invalid first header. Tests run the worker on a second
stack, check the bytes programmed into the simulated NOR and observe the
two-second reset timer. The timer never fires in this test.

## Cache and NOR transfers

The [cache driver](../driver/flash_window.c) scans 128 sets of four tags.
Invalidation includes adjacent lines touching the rounded interval.
The [port tests](../tests/flash_port.py) compare tag memory, the controller
registers and the tick delay across a reload. They model the two mask ROM
calls that relinquish and restore the serial flash controller and check
every instruction fetch between them. The emulator treats the CPU trigger
as a no-op. Its effect on hardware remains untested.

The BR23 SPI0 routines share a RAM section because SFC cannot fetch
instructions while it has released the flash pins. The link retains the
same RAM entry points as the BR23 `cpu.a` SPI driver. In the AC63 SDK
2.0.0 `vm.c` object, `load_spi_code2cache` returns immediately and
`sfc_nop_delay` only stores its volatile argument. SI has both hooks.
Chip select also writes the inlined delay value of 10 on each edge.
The [port tests](../tests/diff/test_diff_nor.py) check the stack writes and bus activity.

The [SPI0 path](../driver/nor_spi.c) reads the mode from the SFC while
the port is suspended. Its [byte transfers](../driver/nor_transfer.c) run in
RAM and send the low 24 bits of the flash offset, most significant byte
first. Dual and quad continuous reads omit the opcode.
Reading the JEDEC ID exits continuous mode and issues a dummy read to
restore it. Register-level tests compare CS, clock widths, byte traffic,
acknowledgements and output for all 16 mode values. The SPI0 lane helpers
use two lines in mode 8 and four in mode 9. The read dispatcher accepts
only modes 0 through 7. Its caller reports the requested size even if a
mode is unsupported or a transfer count has been truncated to 16 bits.

Page programming uses either byte writes or hardware DMA. The SPI0 model
applies writes and erasures at chip deselection and demands a write-enable
command for each page. Tests exercise the status polling delay and all
three erase sizes. The driver rejects an erase if its aligned address
equals the aligned flash limit. That equality test is not a general bounds
check.

## VM banks

The [VM store](../storage/vm.c) reads the partition descriptor on every
open. A second open requests a reset without changing the index.
Startup caps the length at 16 KiB and halves it, leaving an odd byte
unused. Only alignment code 1 below 8 KiB selects page erases.
When a copy completed before the old bank was erased, startup writes
the previous active bit as a 32-bit word to the copied bank before
selecting it. Both recovery paths use the same stack word.
The in-memory index contains one 16-bit offset per key. Startup scans
records until the first failed CRC, including the 4095-byte body implied
by an erased header. A dirty tail or more than 80 percent occupancy
triggers [compaction](../storage/vm_collect.c). The collector copies live
records to the other bank in key order through a 256-byte stack buffer.
It leaves a pending spare untouched. If a record no longer fits after
indexing, it formats both banks. The [recovery tests](../tests/diff/test_diff_vm.py)
compare the index, bank contents, erase and programming sequence for
different combinations of bank marks and partial transfers.
The [writer](../storage/vm_write.c) tests for a duplicate using a read of the
requested size. A shorter, identical prefix can suppress a write. Both
write entry points program the header normally. Only the second uses DMA
for the body. If the header fits and the device rejects the body, the
writer still publishes the new offset. A subsequent [record read](../storage/vm_access.c)
checks the entire stored body against the CRC byte, even for a prefix.

The coupled ARM and SI test sends model 130 and requests Switch pairing.
Both records reach synthetic NOR through the SPI1 interrupt, record router,
VM, flash driver and SPI0 registers. No record, page programming or erase
routine is intercepted on this path. The differential test also changes the model, issues
pairing requests for both wireless modes and reads back keys 21 and 121
from fresh instances initialized with only the retained NOR banks.

## Record routing and peer addresses

The [record router](../storage/router.c) visits three backends in the
[BR23 registry order](../reconstruction/stores.ld). Each entry has six
callbacks, including indexed reads. User keys 1 through 49 and SDK keys
50 through 99 go directly to VM. Keys 512 through 700 use the file.
For other keys the first backend to return exactly one wins. Reads check
that choice again and fall back to the file on a nonpositive result,
even if the first lookup also used that file. Key 102 first checks the six-byte
bootloader address and its big-endian CRC. The [routing tests](../tests/diff/test_diff_storage.py)
replace each backend separately and compare the calls and CRC register
traffic. They assume CRC-16/XMODEM for the peripheral. Higher-level
[record tests](../tests/records.py) supply individual record bodies directly.

The [address store](../storage/address.c) maps two fixed six-byte slots in
`mnt/sdfile/app/btif`. Each has a four-byte header with an eight-bit check
value, a twelve-bit key and a twelve-bit size. Reads use the slot position
to identify the key. Writes require an erased header. A malformed slot at
startup can trigger erasure of both slots. The tests intercept file and
erase operations on synthetic data and exercise the allocator and mutexes.

The first slot stores the Bluetooth address (102). The second stores the
[oscillator correction](../bluetooth/radio_config.c) (110). The latter wraps a
signed 32-bit value in its own little-endian CRC16. The radio checks all
four bytes and uses the low half as a signed correction. Values outside
−200 through 200 become zero, but a valid CRC still sets the calibrated
flag and blocks later adjustments. [Calibration tests](../tests/diff/test_diff_radio.py)
compare the inline restore path, adjustment, record writes and register
tables shared by Classic and LE.

## File configuration

The [file configuration reader](../storage/config.c) checks a list starting
at offset 512 of `btif` before using the defaults in `cfg_tool.bin`. Its
first record determines whether the list is enabled. A failed lookup,
including a later checksum error, falls back to the defaults. Key 101 has
twenty Bluetooth names, each with an enable byte and a 32-byte payload.
As in the application, the reader assumes a well-formed mapped region and
does not validate every span against the file size.
