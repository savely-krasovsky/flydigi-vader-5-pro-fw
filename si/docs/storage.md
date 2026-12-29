# Flash and records

[SI 3.6.0.5](../README.md)

## SPI0 and instruction fetch

Code runs from the same flash that holds the records. The serial flash
controller (SFC) must be off while the [flash driver](../cpu/br23/flash.c) uses
SPI0, or while the [clock divider](../cpu/br23/sfc.c) changes. All code that runs
in between has to be in RAM, with interrupts off.
[ramcode.ld](../linker/ramcode.ld) collects these functions from the
`.ram_code` sections of the drivers. The [tests](../tests/flash.py)
reject a fetch from flash in that time.

Bytes below the mapped area come over SPI0 and are whitened with the CCITT
polynomial, seed `0xffff`. The driver removes that. Reads inside the mapped area
are ordinary loads and need nothing.

These quirks of the factory driver remain:

* `flash_write` reports the full length even for a write past the end of the
  flash.
* An erase is rejected only if its aligned address equals the limit. This is not
  a bounds check.
* A direct read supports SFC modes 0 to 7 and a 16-bit length. The caller sees
  success in any case.

The [cache](../cpu/br23/flash.c) has 128 sets of four 32-byte lines. The emulator
does not model the write that starts an invalidation, so its effect is untested.

## Flash map

| Region | Start | End (exclusive) |
| --- | --- | --- |
| Application directory | `0x3000` | `0x30c0` |
| Application, including the RAM copy | `0x30c0` | `0x3841c` |
| Configuration defaults, `cfg_tool.bin` | `0x3841c` | `0x3878c` |
| Protected range (PRCT) | `0` | `0x39000` |
| Two VM banks | `0x7c000` | `0x7e000` |
| Address slots and overrides (BTIF) | `0x7e000` | `0x7f000` |

Flash offset `0x3000` is mapped at `0x1e00000`. The directory has 32-byte
entries. Offsets of the program and the defaults are relative to it, those of
VM, PRCT and BTIF are absolute. [SDFILE](../storage/sd_mount.c) resets the chip
unless the directory has a `vm` entry before its last one.

## Records

[records_read and records_write](../storage/router.c) choose a store by the key:

| Keys | Store |
| --- | --- |
| 1 to 99 | VM |
| 512 to 700 | Configuration file |
| Other | The first of address slots, VM and file that has the key. Reads fall back to the file |

For the address, key 102, a value from the bootloader comes first if its CRC is
right. [router.h](../storage/router.h) defines the ranges and system keys.
The [gamepad](../apps/gamepad/include/records.h) supplies its own keys for
the model, profile, peers, calibration and settings.

### VM

The [VM](../storage/vm.c) is a log of records in one of two banks. A record is a
four-byte little-endian header and the body. From the low bits up, the header
has 8 bits of CRC, 12 of key and 12 of length. The CRC is the low byte of a
CRC16. The last record of a key counts. Keys go up to 127.

When the bank is over 80% full or has a damaged tail, the
[collector](../storage/vm_write.c) copies the live records to the other bank.
The first word of a bank is its state. Each step only clears bits, so it needs
no erase:

| Mark | State |
| --- | --- |
| `0xddeebb77` | Copy in progress |
| `0xddeeaa55` | Copied, the old bank is still there |
| `0x55aaaa55` | In use |

If power fails in between, the next start finishes or repeats the copy. If the
records do not fit, both banks are formatted.

Two quirks: a write is skipped if the stored record starts with the same bytes,
so it cannot shorten a record to its own prefix. And the index takes the new
record even if the flash rejects its body.

### Address slots

[Two slots](../storage/address.c) at the start of BTIF hold the Bluetooth
address (102) and the correction of the oscillator (110). Each has a four-byte
header like that of the VM and six bytes. The position of the slot decides the
key. A slot can only be written once after an erase. A damaged slot at startup
erases the whole sector.

Record 110 is a signed 32-bit value with a little-endian CRC16 of its own. The
radio uses the low half. A value outside -200 to 200 counts as zero, but still
marks the radio as calibrated.

### Configuration file

[config.c](../storage/config.c) looks at offset 512 of BTIF for overrides, then
in `cfg_tool.bin`. If the first override is damaged, the list is ignored. Key
101 has twenty Bluetooth names, each an enable byte and 32 bytes of text. The
reader trusts the lengths in the file.

## Firmware update

The [update task](../storage/update_task.c) replaces the slot that does not run.
The directory has two entries for them, `app_dir_head` and `app_dir_head2`.

1. Check the first entry of the image and the chip ID.
2. Write the chunks and erase sectors ahead of them.
3. Read the image back and check its CRC.
4. Write the header of the image with the next sequence number, and erase the
   files that the image marks.
5. Reset after two seconds.

The image arrives over the [serial profile](../apps/gamepad/bt/serial.c), which waits
for each chunk to be written. The [tests](../tests/diff/test_diff_update.py) use
a model of the flash.
