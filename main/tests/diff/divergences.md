# Divergences from the factory image

Every case in which this image answers differently from the factory one on
purpose. The harness reads this file: a case listed here passes only while both
images give the recorded answers. [The README](README.md#divergencesmd) has the
form of an entry.

### DV-1: a short RADIO_CMD_VERSION is traced and turned down

- Cases: `command:dry=(True|False),slot=\d:00/(?P<size>[012])/[0-9a-f]*`
- Reference: `\(None \(\) None \(\) \(\)\)`
- Image: `\(None \(\(trace 0x00 ERR plen%u {size}\)\) None \(\) \(\)\)`
- Commit: `8899314`
- Why: The factory image reads three bytes whatever the size, so a short report takes its version from the bytes after it. This image turns it down and traces its size.

### DV-2: an empty RADIO_CMD_LINK_FLAGS is traced and turned down

- Cases: `command:dry=(True|False),slot=\d:04/0/[0-9a-f]*`
- Reference: `\(None \(\) None \(\) \(\)\)`
- Image: `\(None \(\(trace 0x04 ERR plen%u 0\)\) None \(\) \(\)\)`
- Commit: `8899314`
- Why: The factory image counts an empty payload and, on the 50th, takes the byte after it as the flags. This image traces it and neither counts nor reads it.

### DV-3: runs of RADIO_CMD_LINK_FLAGS with empty payloads

- Cases: `flags:(?=.*/0).*`
- Reference: `\((\(\d+ None \(\(status_flags [01]\)\)\) ?)*\)`
- Image: `\((\(\d+ None \(\((trace 0x04 ERR plen%u 0|status_flags [01])\)\)\) ?)*\)`
- Commit: `8899314`
- Why: As DV-2, over a run: an empty payload does not count towards the 50th, so the flags are looked at later in the run. The rule takes only answers made of these traces and status flags.

### DV-4: a new trigger program starts with the trigger let go

- Case: `latch:load(0,b'\x00d2\x00\x00@@@\x01\x06');latch(0,[200]);load(0,b'\x00\xc8\x96\x00\x00@@@\x01\x06');latch(0,[150,120,0,199,200,160,100])`
- Reference: `(ff ff000000ffff00)`
- Image: `(ff 00000000ffff00)`
- Commit: `fbc588a`
- Why: The factory image keeps a trigger held across a new program, so it reads 255 below the new press point. This image lets go when a program is loaded.

### DV-5: imu_init() is true when the motion sensor configures

- Cases: `imu_init:6a:(None|0):[0-9a-f=,]*`
- Reference: `\(0 \((\((write|read|delay)( \d+)+\) ?)+\)\)`
- Image: `\(1 \((\((write|read|delay)( \d+)+\) ?)+\)\)`
- Commit: `2264a76`
- Why: The factory image answers the opposite of whether the sensor configured, and start-up ignores the answer. This image answers it right, so a sensor that did not configure gives no motion data. The register traffic is the same.

### DV-6: imu_init() is false when the motion sensor does not configure

- Cases: `imu_init:(?!6a:(None|0):)[0-9a-f]{2}:\w+:[0-9a-f=,]*`
- Reference: `\(1 \((\((write|read|delay)( \d+)+\) ?)+\)\)`
- Image: `\(0 \((\((write|read|delay)( \d+)+\) ?)+\)\)`
- Commit: `2264a76`
- Why: As DV-5, for a sensor that is missing, has another identity or does not power down.

### DV-7: a version 5 to 9 layer past the limits of an expanded layer is refused

- Cases: `load:v[5-9] (?:[67] bindings|(?:33|40) activators|(?:17|20) macros|rich [1-4], .* \((?:bindings|activators|macros)\))`
- Reference: `\(0 [0-9a-f]{8}\)`
- Image: `\(5 (?:49827b0d|2954067c)\)`
- Commit: `4930728`
- Why: With more than five bindings, 32 activators or 16 macros the factory loader reads past what it expanded and runs bytes as something they are not. This image refuses the blob whole, as version 10 does in both images, and keeps the mapping it had.

### DV-8: from flash, a version 5 to 9 layer past the limits of an expanded layer gives way to the default mapping

- Cases: `flash:v[5-9] (?:6 bindings|33 activators|17 macros)`
- Reference: `\(0 \(32 5aa5a3010005[0-9a-f]{54}\) \(\) [0-9a-f]{8} \(\)\)`
- Image: `\(0 \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx Mp RlFail load\) c35880cd \(\)\)`
- Commit: `f587292`
- Why: As DV-7, for a record the cache finds in flash at boot. The engine would refuse it and leave the controller without a mapping, so the cache takes the default one. The record in flash stays.

### DV-9: from the host, a version 5 to 9 layer past the limits of an expanded layer is refused

- Cases: `upload:v[5-9] (?:6 bindings|33 activators|17 macros)`
- Reference: `\(\(\(32 5aa5a40000[0-9a-f]{56}\) [0-9a-f]{8} \(32 5aa5a40200[0-9a-f]{56}\)\) \(32 5aa5a30100[0-9a-f]{56}\) \(mbx U A4full r%u len=%u\) [0-9a-f]{8} \(set dev_map_0 \d+ [0-9a-f]{8}\)\)`
- Image: `\(\(\(32 5aa5a40000[0-9a-f]{56}\) [0-9a-f]{8} \(32 5aa5a40204[0-9a-f]{56}\)\) \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx U A4full r%u len=%u\) 2954067c \(\)\)`
- Commit: `484c2d9`
- Why: As DV-7, for a record the host sends with PROFILE_WRITE. The factory image answers OK, stores it and runs it misread. This image refuses it, and the cache, the flash and the mapping in use stay as they were.

### DV-10: a version 5 to 9 macro of more than 32 steps leaves the mapping as it was

- Cases: `load:v[5-9] (?:(?:33|40) steps|rich [1-4], .* \(steps\))`
- Reference: `\(5 [0-9a-f]{8}\)`
- Image: `\(5 (?:49827b0d|2954067c)\)`
- Commit: `4930728`
- Why: Both images refuse the blob, but the factory loader has by then replaced half of the live mapping and runs with it. This image checks the whole blob before it changes anything.

### DV-11: from flash, a version 5 to 9 macro of more than 32 steps gives way to the default mapping

- Cases: `flash:v[5-9] 33 steps`
- Reference: `\(0 \(32 5aa5a3010005[0-9a-f]{54}\) \(mbx Mp RlFail load\) [0-9a-f]{8} \(\)\)`
- Image: `\(0 \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx Mp RlFail load\) c35880cd \(\)\)`
- Commit: `f587292`
- Why: As DV-10, for a record the cache finds in flash at boot: the factory engine runs the half-loaded mapping, this image the default one, as in DV-8.

### DV-12: from the host, a version 5 to 9 macro of more than 32 steps is refused

- Cases: `upload:v[5-9] 33 steps`
- Reference: `\(\(\(32 5aa5a40000[0-9a-f]{56}\) [0-9a-f]{8} \(32 5aa5a40200[0-9a-f]{56}\)\) \(32 5aa5a30100[0-9a-f]{56}\) \(mbx U A4full r%u len=%u mbx Mp RlFail load\) [0-9a-f]{8} \(set dev_map_0 \d+ [0-9a-f]{8}\)\)`
- Image: `\(\(\(32 5aa5a40000[0-9a-f]{56}\) [0-9a-f]{8} \(32 5aa5a40204[0-9a-f]{56}\)\) \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx U A4full r%u len=%u\) 2954067c \(\)\)`
- Commit: `484c2d9`
- Why: As DV-10, for a record the host sends with PROFILE_WRITE. The factory image answers OK, writes it to flash and runs the half-loaded mapping. This image answers that the record is refused, as in DV-9.

### DV-13: high version bytes do not drop the zones of one layer

- Cases: `load:v0x[0-9a-f]*0[56] rich 1 as v10`
- Reference: `\(0 2c8f74da\)`
- Image: `\(0 318753d4\)`
- Commit: `eb934dc`
- Why: The version byte is 5 or 6 with a byte above it set, laid out as version 10. The factory loader measures the layer by all four bytes but expands it by the low one, and leaves out its zones. This image uses the four bytes both times. Neither flash nor the host can load such a blob.

### DV-14: high version bytes do not drop the zones of two layers

- Cases: `load:v0x[0-9a-f]*0[56] rich 2 as v10`
- Reference: `\(0 0e5be79c\)`
- Image: `\(0 1353c092\)`
- Commit: `eb934dc`
- Why: As DV-13, with two layers.

### DV-15: an erase that ends with the slot leaves the page after it

- Cases: `usb-erase:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8}; erase [0-9a-f]{8} pages (?P<first>080[4-7][0-9a-f]000)-08080000; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(ok \(erase {first} 08080000\)\) \(04{offset}00000000\)\)`
- Image: `\(\(ok\) \(ok \(erase {first} 0807f000\)\) \(04{offset}00000000\)\)`
- Commit: `28f9ed5`
- Why: The erase takes the page after the last byte along, and the factory loader does so at the end of the slot too, where that page is not part of the slot. This image stops at the last page of the slot.

### DV-16: an erase of nothing at the end of the slot erases nothing

- Cases: `usb-erase:at 00000400=08080000; erase 00000000 pages 08080000-08080000; position 00000400`
- Reference: `\(\(ok\) \(ok \(erase 08080000 08080000\)\) \(040000040000000000\)\)`
- Image: `\(\(ok\) \(ok\) \(040000040000000000\)\)`
- Commit: `28f9ed5`
- Why: As DV-15, with no page of the slot left to erase.

### DV-17: an erase that leaves the slot is refused

- Cases: `usb-erase:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8}; erase [0-9a-f]{8} outside pages (?P<first>[0-9a-f]{8})-(?P<last>080[0-9a-f]{2}000); position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(ok \(erase {first} {last}\)\) \(04{offset}00000000\)\)`
- Image: `\(\(ok\) \(ok\) \(04{offset}00000000\)\)`
- Commit: `28f9ed5`
- Why: The factory loader erases whatever the offset and the size give: the settings, or, with an offset that wraps around, the running application, the boot code or the activation records. This image erases nothing unless the whole range is in the slot.

### DV-18: an erase past the end of the flash is refused

- Cases: `usb-erase:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8}; erase [0-9a-f]{8} outside pages (?P<first>[0-9a-f]{8})-(?!080)[0-9a-f]{5}000; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(ok \(erase {first} 080ff000\) \(erase failed 08100000\)\) \(04{offset}00000000\)\)`
- Image: `\(\(ok\) \(ok\) \(04{offset}00000000\)\)`
- Commit: `28f9ed5`
- Why: As DV-17, up to the first page that is not flash, where the emulated erase fails.

### DV-19: a chunk that leaves the slot is refused

- Cases: `usb-write:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8}; write \d+ outside at (?P<to>[0-9a-f]{7}[02468ace]) (?P<data>[0-9a-f]+); position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(ok \(write {to} {data}\)\) \(02{next}00000000\)\)`
- Image: `\(\(ok\) \(ok\) \(02{offset}00000000\)\)`
- Commit: `28f9ed5`
- Why: The factory loader programs a chunk wherever the offset points. This image programs nothing unless the whole chunk is in the slot, and keeps the offset.

### DV-20: a chunk over the running application is refused

- Cases: `usb-write:at (?P<offset>0050fcff)=08005000; write \d+ outside at 08005000 (?P<first>[0-9a-f]{4})[0-9a-f]*; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(ok \(write failed 08005000 {first}\)\) \(02{offset}00000000\)\)`
- Image: `\(\(ok\) \(ok\) \(02{offset}00000000\)\)`
- Commit: `28f9ed5`
- Why: As DV-19, where the flash is not erased: the factory loader tries, and the first halfword fails.

### DV-21: a chunk that leaves the slot at an odd address is refused

- Cases: `usb-write:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8}; write \d+ outside at (?P<to>[0-9a-f]{7}[13579bdf]) [0-9a-f]+; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(stopped, bus error \(bus error {to}\)\)\)`
- Image: `\(\(ok\) \(ok\) \(02{offset}00000000\)\)`
- Commit: `28f9ed5`
- Why: As DV-19; the factory loader stops at the first halfword, as it does at an odd offset inside the slot. This image refuses that too, see DV-57.

### DV-22: a chunk of more than 60 bytes is refused

- Cases: `usb-chunk:at 00000000=08040000 and fill; write \d+ at 08040000 (?P<data>[0-9a-f]+); position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(ok \(write 08040000 {data}\)\) \(02{next}00000000\)\)`
- Image: `\(\(ok\) \(ok\) \(020000000000000000\)\)`
- Commit: `28f9ed5`
- Why: A report carries 60 bytes of the image. The factory loader programs as many as the size says and takes the rest from what its report buffer holds after them. This image refuses such a size and keeps the offset.

### DV-23: a chunk longer than the report buffer is refused

- Cases: `usb-chunk:at 00000000=08040000 and fill; write \d+ at 08040000 past the buffer; position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(ok \(write 08040000 (?:[0-9a-f]{252}|[0-9a-f]{64} \d+ [0-9a-f]{8})\)\) \(02{next}00000000\)\)`
- Image: `\(\(ok\) \(ok\) \(020000000000000000\)\)`
- Commit: `28f9ed5`
- Why: As DV-22, up to 64 KiB: the factory loader goes on into the SRAM after the buffer. What it finds there belongs to that image, so the rule leaves the data open.

### DV-24: a read that leaves the slot answers with a count of zero

- Cases: `usb-read:at (?P<low>[0-9a-f]{4})(?P<high>[0-9a-f]{4})=[0-9a-f]{8}; read outside [0-9a-f]{8} (?P<holds>[0-9a-f]{120}); position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(013c00{holds}\) \(01{next}00000000\)\)`
- Image: `\(\(ok\) \(010000{high}0{116}\) \(01{low}{high}00000000\)\)`
- Commit: `28f9ed5`
- Why: The factory loader reads out 60 bytes of any address, SRAM included. This image answers with a count of zero, leaves the rest of the report buffer as the host filled it, and keeps the offset.

### DV-25: a read where nothing is mapped answers with a count of zero

- Cases: `usb-read:at (?P<low>[0-9a-f]{4})(?P<high>[0-9a-f]{4})=[0-9a-f]{8}; read outside [0-9a-f]{8}; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(stopped, Invalid memory read \(UC_ERR_READ_UNMAPPED\)\)\)`
- Image: `\(\(ok\) \(010000{high}0{116}\) \(01{low}{high}00000000\)\)`
- Commit: `28f9ed5`
- Why: As DV-24; the factory loader runs into a bus error.

### DV-26: a refused report does not set the offset

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: offset (?P<acts>[0-9a-f]{16}); position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(ok\) \(01{acts}\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: The factory loader takes a SET_REPORT of any length but 0xffff, for any ID, and acts on what its buffer holds then. This image stalls a report that it does not have, one shorter than its descriptor says and one longer than the buffer.

### DV-27: a refused report does not write a chunk

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: write [1-9]\d* at (?P<to>[0-9a-f]{8}) (?P<data>[0-9a-f]+); position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(ok \(write {to} {data}\)\) \(02{next}00000000\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-26.

### DV-28: a refused report does not write an empty chunk

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: write 0 at [0-9a-f]{8} ; position (?P=offset)`
- Reference: `\(\(ok\) \(ok\) \(02{offset}00000000\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-26.

### DV-29: a refused report does not write the activation record

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: record (?P<data>[0-9a-f]{24}); position (?P=offset)`
- Reference: `\(\(ok\) \(ok \(erase 08004000 08004000\) \(write 08004000 {data}\)\) \(03{offset}00000000\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-26.

### DV-30: a refused report does not erase

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: erase [0-9a-f]{8} pages (?P<first>[0-9a-f]{8})-(?P<last>[0-9a-f]{8}); position (?P=offset)`
- Reference: `\(\(ok\) \(ok \(erase {first} {last}\)\) \(04{offset}00000000\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-26.

### DV-31: a refused report does not restart the controller

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: restart; position 00000000`
- Reference: `\(\(ok\) \(restart\) \(0{18}\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-26.

### DV-32: a report the loader does not have is stalled

- Cases: `usb-(?:short|long|unknown):at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d+ length \d+: nothing, report (?P<sent>[0-9a-f]{2}); position (?P=offset)`
- Reference: `\(\(ok\) \(ok\) \({sent}{offset}00000000\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-26, for a report that neither loader acts on: the factory one takes it and says nothing, so that the host believes it was carried out.

### DV-33: a request for more than the report buffer is stalled

- Cases: `usb-get-long:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; get \d (?:length (?P<length>\d+)) (?P<holds>[0-9a-f]{126}); position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(\(the same packet up to {length} 01{holds}\)\) \(01{next}00000000\)\)`
- Image: `\(\(ok\) \(stall\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: The factory loader answers with the first 64 bytes of its buffer over and over. This image stalls the request, and a read does not move the offset.

### DV-34: a request for 0xffff bytes does not lock endpoint 0

- Cases: `usb-get-long:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; get \d length 65535 [0-9a-f]{126}; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(nak\) \(nak\)\)`
- Image: `\(\(ok\) \(stall\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: The control code reads the length 0xffff as the mark of a request that the class defers, and takes every SETUP packet after it for that same request. The factory loader does not answer again until the controller restarts. This image stalls the request.

### DV-35: a report of 0xffff bytes does not lock endpoint 0

- Cases: `usb-lock:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set \d length 65535; get 1 length 9; bus reset; get 1 length 9`
- Reference: `\(\(ok\) \(nak after 0\) \(nak\) \(nak\) \(nak\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(01{offset}00000000\) \(1201000200000040\) \(01{offset}00000000\)\)`
- Commit: `20859a4`
- Why: As DV-34, for a report from the host. Not even a bus reset ends it in the factory loader.

### DV-36: a report that broke off does not set the offset later

- Cases: `usb-broken:at 00010000=08040100; set 1 length (?!100 [0-9a-f]+ up to data)(?:63|100) (?P<body>[0-9a-f]+) up to (?:data|packet); (?:configure|bus reset); get 1 length 9; offset (?P=body); get 1 length 9; stored record`
- Reference: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(01{body}\) \(ok\) \(01{body}\) \(01[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(010001000000000000\) \(ok\) \(01{body}\) \(01[0-9a-f]{24}\)\)`
- Commit: `2d3d2bd`
- Why: The factory loader carries a report out at the end of the next request without data, whichever that is, so one that the host broke off acts later on whatever the buffer holds. This image forgets it at the next SETUP packet and at a bus reset.

### DV-37: a report that broke off does not write its chunk later

- Cases: `usb-broken:at 00010000=08040100; set 2 length (?!100 [0-9a-f]+ up to data)(?:63|100) 3c00(?P<body>[0-9a-f]{120}) up to (?:data|packet); (?:configure|bus reset); get 1 length 9; write 60 at 08040100 (?P=body); get 1 length 9; stored record`
- Reference: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\)) \(write 08040100 {body}\)\) \(023c01000000000000\) \(ok \(write 0804013c {body}\)\) \(027801000000000000\) \(02[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(020001000000000000\) \(ok \(write 08040100 {body}\)\) \(023c01000000000000\) \(02[0-9a-f]{24}\)\)`
- Commit: `2d3d2bd`
- Why: As DV-36. A host that starts over and sends the chunk again finds it written twice in the factory loader, and everything after it 60 bytes further on.

### DV-38: a report that broke off does not write the activation record later

- Cases: `usb-broken:at 00010000=08040100; set 3 length (?!100 [0-9a-f]+ up to data)(?:63|100) (?P<body>[0-9a-f]+) up to (?:data|packet); (?:configure|bus reset); get 1 length 9; record (?P=body); get 1 length 9; stored record`
- Reference: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\)) \(erase 08004000 08004000\) \(write 08004000 {body}\)\) \(030001000000000000\) \(ok \(erase 08004000 08004000\) \(write 08004000 {body}\)\) \(030001000000000000\) \(03{body}\)\)`
- Image: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(030001000000000000\) \(ok \(erase 08004000 08004000\) \(write 08004000 {body}\)\) \(030001000000000000\) \(03{body}\)\)`
- Commit: `2d3d2bd`
- Why: As DV-36.

### DV-39: a report that broke off does not erase later

- Cases: `usb-broken:at 00010000=08040100; set 4 length (?!100 [0-9a-f]+ up to data)(?:63|100) (?P<body>[0-9a-f]+) up to (?:data|packet); (?:configure|bus reset); get 1 length 9; erase [0-9a-f]{8} pages (?P<first>[0-9a-f]{8})-(?P<last>[0-9a-f]{8}); get 1 length 9; stored record`
- Reference: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\)) \(erase {first} {last}\)\) \(040001000000000000\) \(ok \(erase {first} {last}\)\) \(040001000000000000\) \(04[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(040001000000000000\) \(ok \(erase {first} {last}\)\) \(040001000000000000\) \(04[0-9a-f]{24}\)\)`
- Commit: `2d3d2bd`
- Why: As DV-36.

### DV-40: a report that broke off does not restart the controller later

- Cases: `usb-broken:at 00010000=08040100; set 5 length (?!100 [0-9a-f]+ up to data)(?:63|100) (?P<body>[0-9a-f]+) up to (?:data|packet); (?:configure|bus reset); get 1 length 9; restart; get 1 length 9; stored record`
- Reference: `\(\(ok\) \(ok\) \(restart\) \(0{18}\) \(restart\) \(0{18}\) \(00[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(050001000000000000\) \(restart\) \(0{18}\) \(00[0-9a-f]{24}\)\)`
- Commit: `2d3d2bd`
- Why: As DV-36.

### DV-41: a report that broke off does not run on bytes read from the slot

- Cases: `usb-broken:at 00010000=08040100; read 08040100; set 4 length 63 00100000 up to setup; (?:configure|bus reset); get 1 length 9`
- Reference: `\(\(ok\) \(01(?P<read>[0-9a-f]{16})[0-9a-f]+\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(01(?P=read)\)\)`
- Image: `\(\(ok\) \(01[0-9a-f]+\) \(ok\) \((?:ok|\(ok [0-9a-fok ]+\))\) \(013c01000000000000\)\)`
- Commit: `2d3d2bd`
- Why: As DV-36, after a read. The buffer holds the report last sent under its ID and the bytes read since, so the factory loader takes the first bytes of the slot for an offset, and the next chunk goes wherever they point.

### DV-42: a chunk whose padding reaches a second packet is written

- Cases: `usb-set:at (?P<low>[0-9a-f]{2})(?P<high>[0-9a-f]{6})=(?P<to>[0-9a-f]{8}) and fill; set 2 length 65: write 0 at (?P=to) ; position (?P=low)(?P=high)`
- Reference: `\(\(ok\) \(ok\) \(02{low}{high}00000000\)\)`
- Image: `\(\(ok\) \(ok \(write {to} [0-9a-f]{120}\)\) \(023c{high}00000000\)\)`
- Commit: `25478a0`
- Why: The factory loader puts every packet of a report at the start of its buffer, so the second one covers the ID and the size of the chunk. This image puts each packet after the one before.

### DV-43: an activation record whose padding reaches a second packet keeps its first byte

- Cases: `usb-set:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set 3 length 65: record 00(?P<rest>[0-9a-f]{22}); position (?P=offset)`
- Reference: `\(\(ok\) \(ok \(erase 08004000 08004000\) \(write 08004000 00{rest}\)\) \(03{offset}00000000\)\)`
- Image: `\(\(ok\) \(ok \(erase 08004000 08004000\) \(write 08004000 [0-9a-f]{2}{rest}\)\) \(03{offset}00000000\)\)`
- Commit: `25478a0`
- Why: As DV-42; the last packet holds the 65th byte and its padding, and the padding became the first byte of the record.

### DV-44: a report longer than a packet keeps its ID

- Cases: `usb-broken:at 00010000=08040100; set (?P<id>[1-5]) length 100 [0-9a-f]+ up to data; (?:(?:configure|bus reset|suspend|read 08040100); )?get 1 length 9; .*`
- Reference: `\(\(ok\) \(ok\) (?:\((?:ok|awake|\(ok [0-9a-fok ]+\)|003c00[0-9a-f]{120})\) )?\(00[0-9a-f]{16}\) \((?:ok|restart)(?: \((?:erase|write) [0-9a-f ]+\))*\) \((?:00|0{id})[0-9a-f]{16}\) \((?:00|0{id})[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(ok\) (?:\((?:ok|awake|\(ok [0-9a-fok ]+\)|0{id}3c00[0-9a-f]{120})\) )?\(0{id}[0-9a-f]{16}\) \((?:ok|restart)(?: \((?:erase|write) [0-9a-f ]+\))*\) \((?:00|0{id})[0-9a-f]{16}\) \((?:00|0{id})[0-9a-f]{24}\)\)`
- Commit: `25478a0`
- Why: As DV-42, for a report that broke off after its last packet. Nothing carries it out in either image; the ID in the answers after it shows what the buffer holds.

### DV-45: a request for more than a packet reads on

- Cases: `usb-get:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; get [123] length (?P<length>65|12[678]); position (?P<next>[0-9a-f]{8})`
- Reference: `\(\(ok\) \(\(the same packet up to {length} 01[0-9a-f]{126}\)\) \(01{next}00000000\)\)`
- Image: `\(\(ok\) \(01[0-9a-f]{128,254}\) \(01{next}00000000\)\)`
- Commit: `25478a0`
- Why: The factory loader answers with the first 64 bytes of its buffer over and over. This image goes on with the bytes after them. The report itself is in the first 63 bytes of either answer.

### DV-46: a request for more than a packet reads on until it breaks off

- Cases: `usb-broken:at 00010000=08040100; get [123] length 100 for 2 packets; (?:(?:configure|bus reset|suspend|read 08040[0-9a-f]{3}|restart); )?get 1 length 9; get [123] length 63; get 1 length 9`
- Reference: `\(\(ok\) \(\((?P<packet>[0-9a-f]{72})[0-9a-f]{56} (?P=packet)\)\)(?: \((?:ok|awake|restart|\(ok [0-9a-fok ]+\)|[0-9a-f]+)\)){3,4}\)`
- Image: `\(\(ok\) \(\((?P<packet>[0-9a-f]{72})[0-9a-f]{56} (?!(?P=packet))[0-9a-f]{72}\)\)(?: \((?:ok|awake|restart|\(ok [0-9a-fok ]+\)|[0-9a-f]+)\)){3,4}\)`
- Commit: `25478a0`
- Why: As DV-45.

### DV-47: a GET_REPORT with data from the host is stalled

- Cases: `usb-direction:at 00010000=08040100; get (?P<id>[123]) the wrong way round; get 1 length 9`
- Reference: `\(\(ok\) \(ok\) \(0{id}(?:00|3c)01000000000000\)\)`
- Image: `\(\(ok\) \(stall after 0\) \(010001000000000000\)\)`
- Commit: `1bfd3d8`
- Why: The factory loader does not compare the direction that the host gives with the request. It runs the handler, which for report 2 moves the offset on, and then takes data that nothing uses. This image stalls the request.

### DV-48: a SET_REPORT with data to the host is stalled

- Cases: `usb-direction:at 00010000=08040100; set [1-5] the wrong way round; get 1 length 9`
- Reference: `\(\(ok\) \(010001[0-9a-f]{120}\) \(010001000000000000\)\)`
- Image: `\(\(ok\) \(stall\) \(010001000000000000\)\)`
- Commit: `1bfd3d8`
- Why: As DV-47. The factory loader answers with its report buffer, and has noted that a report is on its way.

### DV-49: a report under the ID of another does not set the offset

- Cases: `usb-identity:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set (?!1 )\d length \d+: offset (?P<acts>[0-9a-f]{16}); position [0-9a-f]{8}; stored record`
- Reference: `\(\(ok\) \(ok\) \(01{acts}\) \(01[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(stall\) \(01{offset}00000000\) \(01[0-9a-f]{24}\)\)`
- Commit: `37fc27d`
- Why: The factory loader picks the handler by the first byte of the data and does not compare it with the ID in the SETUP packet, so a short report could run as a long one on old bytes. This image stalls the status stage and carries nothing out.

### DV-50: a report under the ID of another does not write a chunk

- Cases: `usb-identity:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set (?!2 )\d length \d+: write [1-9]\d* at (?P<to>[0-9a-f]{8}) (?P<data>[0-9a-f]+); position (?P<next>[0-9a-f]{8}); stored record`
- Reference: `\(\(ok\) \(ok \(write {to} {data}\)\) \(02{next}00000000\) \(02[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(stall\) \(02{offset}00000000\) \(02[0-9a-f]{24}\)\)`
- Commit: `37fc27d`
- Why: As DV-49.

### DV-51: a report under the ID of another does not write the activation record

- Cases: `usb-identity:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set (?!3 )\d length \d+: record (?P<data>[0-9a-f]{24}); position (?P=offset); stored record`
- Reference: `\(\(ok\) \(ok \(erase 08004000 08004000\) \(write 08004000 {data}\)\) \(03{offset}00000000\) \(03{data}\)\)`
- Image: `\(\(ok\) \(stall\) \(03{offset}00000000\) \(03[0-9a-f]{24}\)\)`
- Commit: `37fc27d`
- Why: As DV-49.

### DV-52: a report under the ID of another does not erase

- Cases: `usb-identity:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set (?!4 )\d length \d+: erase [0-9a-f]{8} pages (?P<first>[0-9a-f]{8})-(?P<last>[0-9a-f]{8}); position (?P=offset); stored record`
- Reference: `\(\(ok\) \(ok \(erase {first} {last}\)\) \(04{offset}00000000\) \(04[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(stall\) \(04{offset}00000000\) \(04[0-9a-f]{24}\)\)`
- Commit: `37fc27d`
- Why: As DV-49.

### DV-53: a report under the ID of another does not restart the controller

- Cases: `usb-identity:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set (?!5 )\d length \d+: restart; position 00000000; stored record`
- Reference: `\(\(ok\) \(restart\) \(0{18}\) \(00[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(stall\) \(05{offset}00000000\) \(05[0-9a-f]{24}\)\)`
- Commit: `37fc27d`
- Why: As DV-49.

### DV-54: a report the loader does not have is stalled under the ID of another

- Cases: `usb-identity:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8} and fill; set (?!x )\d length \d+: nothing, report (?P<sent>[0-9a-f]{2}); position (?P=offset); stored record`
- Reference: `\(\(ok\) \(ok\) \({sent}{offset}00000000\) \({sent}[0-9a-f]{24}\)\)`
- Image: `\(\(ok\) \(stall\) \({sent}{offset}00000000\) \({sent}[0-9a-f]{24}\)\)`
- Commit: `37fc27d`
- Why: As DV-49, for a first byte that names no report. Neither loader acts on it; the factory one tells the host that all went well.

### DV-55: an unknown string stalls after a response that broke off

- Cases: `usb-string:left response; string (?:[5-9]|\d{2,}); get 1 length 9`
- Reference: `\(\(left\) \(stopped, Invalid memory read \(UC_ERR_READ_UNMAPPED\)\)\)`
- Image: `\(\(left\) \(stall\) \(0{18}\)\)`
- Commit: `0c2240d`
- Why: The lookup of a string that does not exist gives no length, and the factory loader goes on with what the response before had left to send, from the address 0. This image starts every request with nothing to send.

### DV-56: a report before any response is received

- Cases: `usb-first:power on, set 1 length 63 0001; position 00000000`
- Reference: `\(\(ok\) \(0{18}\)\)`
- Image: `\(\(ok\) \(010001000000000000\)\)`
- Commit: `47f1cb2`
- Why: The factory loader learns the packet size from its first response, so until then it takes a data packet for one of no bytes: the report is lost and the host is told that all went well. This image sets the size for every request. Any host reads the descriptors first.

### DV-57: a chunk at an odd offset is refused

- Cases: `usb-write:at (?P<offset>[0-9a-f]{8})=[0-9a-f]{8}; write [1-9]\d* at (?P<to>[0-9a-f]{7}[13579bdf]) [0-9a-f]+; position [0-9a-f]{8}`
- Reference: `\(\(ok\) \(stopped, bus error \(bus error {to}\)\)\)`
- Image: `\(\(ok\) \(ok\) \(02{offset}00000000\)\)`
- Commit: `49f67b8`
- Why: The flash takes halfwords at even addresses. An odd one is a bus error on an STM32F1 and ends in the fault handler; what this controller does was not tried. This image programs nothing and keeps the offset.

### DV-58: a chunk after one of an odd size is refused

- Cases: `usb-write:at [0-9a-f]{8}=(?P<first>[0-9a-f]{8}); write \d*[13579] at (?P=first) (?P<data>[0-9a-f]+); write \d+ at (?P<to>[0-9a-f]{7}[13579bdf]) [0-9a-f]+; position [0-9a-f]{8}; at [0-9a-f]{8}=(?P=first); read (?P=first)`
- Reference: `\(\(ok\) \(ok \(write {first} {data}\)\) \(stopped, bus error \(bus error {to}\)\)\)`
- Image: `\(\(ok\) \(ok \(write {first} {data}\)\) \(ok\) \(02[0-9a-f]{8}00000000\) \(ok\) \(013c00{data}(?:ff)*\)\)`
- Commit: `49f67b8`
- Why: As DV-57: a chunk of an odd size leaves the offset odd, and the host has to set it before it writes on.

### DV-59: the cable ends the countdown of a lost link

- Cases: `lost-link:pairing:48 run:(?:1|100|400|490),1 (?:cable:\(1,0\) run:5,1 )?cable:\(1,2\) run:700,1`
- Reference: `\(sleep 501 1 \(\)\)`
- Image: `\(state 6 \(\)\)`
- Commit: `9a89c02`
- Why: A lost Bluetooth link starts a countdown of 500 passes to sleep, and nothing about the link ends it in the factory image: the controller went off after it had moved to the cable. This image ends the countdown when the link is connected again.

### DV-60: a link that is back ends the countdown

- Cases: `lost-link:pairing:48 run:(?:1|100|400|490),1 (?:pairing:49|cable:\(1,2\) run:50,1 cable:\(0,0\)) run:700,1`
- Reference: `\(sleep 501 1 \(\)\)`
- Image: `\(state 8 \(\)\)`
- Commit: `9a89c02`
- Why: As DV-59, for Bluetooth that comes back within the countdown, and for a cable that is plugged in and pulled out again. The factory image goes to sleep on a working link.

### DV-61: a link lost again gets the whole countdown

- Case: `lost-link:pairing:48 run:490,1 pairing:49 run:50,1 pairing:48 run:700,1`
- Reference: `(sleep 501 1 ())`
- Image: `(sleep 1041 1 ())`
- Commit: `9a89c02`
- Why: As DV-59: the first countdown ended when the link came back, so only the second one counts, 500 passes from the second loss.

### DV-62: a stopped macro of version 6 to 9 lets the frames rest

- Cases: `load:v[6-9] (?:(?:0|1|31|32) steps|(?:15|16) macros|macro mode 0 on (?:0 held [136]|4 held [1369]))`
- Reference: `\(0 (?:28222b11|4de28d3e|50098feb|7992c4d0|94c5545c|ecc200ac)\)`
- Image: `\(0 (?:0604c936|65c1244f|66b874f2|b760df9e|e4cc136d)\)`
- Commit: `8fad840`
- Why: In the factory image a macro of mode 0 that is stopped before its end leaves the player marked as stopping, so a right trigger whose curve starts above zero stays pressed after it is let go. This image clears the mark. The mark also let the next macro play its first step at once; now every start before version 10 waits one sample. An answer is a digest of all frames of a run, so the rule lists them.

### DV-63: a stopped macro of version 10 lets the frames rest

- Cases: `load:v10 macro mode 0 on (?:0 held [13]|4 held [1369])`
- Reference: `\(0 (?:084e25ce|1d6ff74c|2a4ba7fc|5a6827e7)\)`
- Image: `\(0 (?:24fb722e|5d12d4bd|736aaba2|74e162eb)\)`
- Commit: `8fad840`
- Why: As DV-62. Version 10 plays the first step in the sample of the key in both images, so only the frames at rest differ.

### DV-64: a stopped macro of version 5 lets the frames rest

- Cases: `load:v5 (?:(?:0|1|31|32) steps|(?:15|16) macros|macro mode 0 on (?:0 held [136]|4 held [1369]))`
- Reference: `\(0 (?:18471127|419b9637|895b95b1|adf00f75|bd6e8f2d|caf934f1)\)`
- Image: `\(0 (?:20750be2|87f77fe4|8a820180|a0fd680e|b59c076b)\)`
- Commit: `8fad840`
- Why: As DV-62. Version 5 has no trigger curve: the frames at rest differ in the code of no media key and in the flag of the motor levels, which are zero.

### DV-65: a macro after a stopped one starts one pass later

- Case: `pass:random:2,1,dev_map_0=f601f1d4584d554c07000000010000002c01900100000000000000000200000000000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140100110100000415010001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac8030003000000000000000000000000000000000000000000000000000001000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140000110100000415000001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac80300030000000000000000000000000000000000000000000000000000010c0000ffff01505a000000000404090000ffff01642800004d03010203ff00,sys.gcfg=0000000a0000000000000000000000000000000000000000000000000000000000000000000000010100000a000800000000000000000000000000000000000000000000000000000000000000000000:run:50,1:buttons:1024 run:2,4 axes:(11892,11302,11548,11846,18276,7090) run:1,100 host:5aa5110400000000000000000000000000000000000000000000000000000015 run:1,1 accel:(7360,-600,-1649) run:20,100 buttons:1280 run:5,100 buttons:0 axes:(11892,11302,11548,11846,7018,7090) run:12,20 host:5aa5a704010000000000000000000000000000000000000000000000000000ac run:8,1`
- Reference: `(None ((board 058081807f0230000000000000000000000000000000ffff 1) (grips 75 85 1) (board 058081807f0230000000000000000000000000000000ffff 2) (board 058080807f00240000000000000000000000000000003cff 22) (board 058080807f00250000000000000000000000000000003cff 4) (board 058080807f00240000000000000000000000000000003cff 1) (board 058081807f0230000000000000000000000000000000ffff 19)) ())`
- Image: `(None ((board 058081807f0230000000000000000000000000000000ffff 1) (grips 75 85 1) (board 058081807f0230000000000000000000000000000000ffff 2) (board 058080807f00240000000000000000000000000000003cff 22) (board 058080807f00250000000000000000000000000000003cff 5) (board 058081807f0230000000000000000000000000000000ffff 19)) ())`
- Commit: `8fad840`
- Why: As DV-62, over whole passes: the profile is of version 7, and the second start of its macro shows one pass of 1 ms later, as its first one does in both images. This case is in the default run.

### DV-66: a macro after a stopped one starts one pass later, another run

- Case: `pass:random:1,0,dev_map_0=f601f1d4584d554c07000000010000002c01900100000000000000000200000000000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140100110100000415010001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac8030003000000000000000000000000000000000000000000000000000001000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140000110100000415000001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac80300030000000000000000000000000000000000000000000000000000010c0000ffff01505a000000000404090000ffff01642800004d03010203ff00,sys.gcfg=0000000a0000000000000000000000000000000000000000000000000000000000000000000000010100000a000800000000000000000000000000000000000000000000000000000000000000000000:run:50,1:axes:(11892,11302,11548,11846,7018,22785) run:20,1 buttons:8192 run:20,4 gyro:(-3033,8071,-6723) run:5,4 buttons:8256 run:20,1 axes:(11892,11302,10173,11846,7018,22785) run:1,4 buttons:139328 run:1,100 axes:(11892,11302,10173,11846,7018,12993) run:20,4 buttons:140352 run:5,100 buttons:664640 run:20,1 axes:(15711,11302,10173,11846,7018,12993) run:20,1 buttons:0 axes:(11892,11302,11548,11846,7018,7090) run:12,20 host:5aa5a704010000000000000000000000000000000000000000000000000000ac run:8,1`
- Reference: `(None ((grips 75 85 1) (serial 5aa5ee100508000000ff008d00c7fe0000000000000000000006000000000062 20) (serial 5aa5ee100508000000ffff8d00c7fe0000000000000000000006000000000061 45) (serial 5aa5ee100508000000ffff8d00c7fe3cdf00000000000000000600000000007c 27) (serial 5aa5ee100508000200ffff8d00c7fe3cdf00000000000000000600000000007e 1) (serial 5aa5ee100508000200ffff8d00c7fe3cdf000000000000000000000000000078 1) (serial 5aa5ee100508000200ffff8d00c7fe3cdf00000000000000000600000000007e 18) (serial 5aa5ee100508000200ffff068be8fe3cdf0000000000000000060000000000a3 11) (serial 5aa5ee100508400200ffff068be8fe3cdf0000000000000000060000000000e3 9) (serial 5aa5ee100508400000ffff7200c7fe0000008100000000000006000000000007 1) (serial 5aa5ee100508000000ffff7200c7fe03001c0000000000000006000000000065 3) (grips 0 0 1) (serial 5aa5ee100508000000ffff7200c7fe03001c0000000000000006000000000065 8) (trace mbx U A7 type=%u id=%02X post 1 0 1) (serial 5aa5a701000000000000000000000000000000000000000000000000000000a8 1) (trace CFG save t=%u id=%02X ok 1 0 1) (serial 5aa5ee100508000000ffff7200c7fe03001c0000000000000006000000000065 7)) ())`
- Image: `(None ((grips 75 85 1) (serial 5aa5ee100508000000ff008d00c7fe0000000000000000000006000000000062 20) (serial 5aa5ee100508000000ffff8d00c7fe0000000000000000000006000000000061 45) (serial 5aa5ee100508000000ffff8d00c7fe3cdf00000000000000000600000000007c 27) (serial 5aa5ee100508000200ffff8d00c7fe3cdf00000000000000000600000000007e 1) (serial 5aa5ee100508000200ffff8d00c7fe3cdf000000000000000000000000000078 1) (serial 5aa5ee100508000200ffff8d00c7fe3cdf00000000000000000600000000007e 18) (serial 5aa5ee100508000200ffff068be8fe3cdf0000000000000000060000000000a3 12) (serial 5aa5ee100508400200ffff068be8fe3cdf0000000000000000060000000000e3 8) (serial 5aa5ee100508400000ffff7200c7fe0000008100000000000006000000000007 1) (serial 5aa5ee100508000000ffff7200c7fe03001c0000000000000006000000000065 3) (grips 0 0 1) (serial 5aa5ee100508000000ffff7200c7fe03001c0000000000000006000000000065 8) (trace mbx U A7 type=%u id=%02X post 1 0 1) (serial 5aa5a701000000000000000000000000000000000000000000000000000000a8 1) (trace CFG save t=%u id=%02X ok 1 0 1) (serial 5aa5ee100508000000ffff7200c7fe03001c0000000000000006000000000065 7)) ())`
- Commit: `8fad840`
- Why: As DV-65, in a case that `DIFF_RUNS=2000` adds.

### DV-67: a macro after a stopped one starts one pass later, another run

- Case: `pass:random:2,1,dev_map_0=f601f1d4584d554c07000000010000002c01900100000000000000000200000000000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140100110100000415010001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac8030003000000000000000000000000000000000000000000000000000001000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140000110100000415000001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac80300030000000000000000000000000000000000000000000000000000010c0000ffff01505a000000000404090000ffff01642800004d03010203ff00,sys.gcfg=0000000a0000000000000000000000000000000000000000000000000000000000000000000000010100000a000800000000000000000000000000000000000000000000000000000000000000000000:run:50,1:axes:(11892,11302,11548,11846,7018,17550) run:5,20 buttons:1024 run:20,20 buttons:2098176 run:2,20 axes:(11892,11302,11548,11846,7018,17485) run:2,1 axes:(11892,10587,11548,11846,7018,17485) run:5,100 buttons:2622464 run:20,20 buttons:0 axes:(11892,11302,11548,11846,7018,7090) run:12,20 host:5aa5a704010000000000000000000000000000000000000000000000000000ac run:8,1`
- Reference: `(None ((board 058081807f0230000000000000000000000000000000ffff 1) (grips 75 85 1) (board 058081807f0210000000000000000000000000000000ff54 9) (board 058081807f8210000000000000000000000000000000ff54 1) (board 058081807f0210000000000000000000000000000000ff54 15) (board 058081807f0210200000000000000000000000000000ff54 2) (board 058081807f0210200000000000000000000000000000ff55 2) (board 05805f807f1210200000000000000000000000000000ff55 2) (board 05805e807f1210200000000000000000000000000000ff55 3) (board 05805d807f1210280000000000000000000000000000ff55 1) (board 05805d807f0210280000000000000000000000000000ff55 1) (board 05805d807f1210280000000000000000000000000000ff56 1) (board 05805d807f9210280000000000000000000000000000ff56 1) (board 05805d807f1210280000000000000000000000000000ff56 4) (board 05805c807f1210280000000000000000000000000000ff56 3) (grips 0 0 1) (board 05805c807f1210280000000000000000000000000000ff56 9) (board 05807d807f1230000000000000000000000000000000ffff 2) (board 05807e807f0230000000000000000000000000000000ffff 4) (board 058080807f0230000000000000000000000000000000ffff 13)) ())`
- Image: `(None ((board 058081807f0230000000000000000000000000000000ffff 1) (grips 75 85 1) (board 058081807f0210000000000000000000000000000000ff54 9) (board 058081807f8210000000000000000000000000000000ff54 1) (board 058081807f0210000000000000000000000000000000ff54 15) (board 058081807f0210200000000000000000000000000000ff54 2) (board 058081807f0210200000000000000000000000000000ff55 2) (board 05805f807f1210200000000000000000000000000000ff55 2) (board 05805e807f1210200000000000000000000000000000ff55 3) (board 05805d807f1210280000000000000000000000000000ff55 1) (board 05805d807f0210280000000000000000000000000000ff55 1) (board 05805d807f1210280000000000000000000000000000ff56 2) (board 05805d807f9210280000000000000000000000000000ff56 1) (board 05805d807f1210280000000000000000000000000000ff56 3) (board 05805c807f1210280000000000000000000000000000ff56 3) (grips 0 0 1) (board 05805c807f1210280000000000000000000000000000ff56 9) (board 05807d807f1230000000000000000000000000000000ffff 2) (board 05807e807f0230000000000000000000000000000000ffff 4) (board 058080807f0230000000000000000000000000000000ffff 13)) ())`
- Commit: `8fad840`
- Why: As DV-65, in a case that `DIFF_RUNS=2000` adds.

### DV-68: a macro after a stopped one starts one pass later, another run

- Case: `pass:random:2,1,dev_map_0=f601f1d4584d554c07000000010000002c01900100000000000000000200000000000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140100110100000415010001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac8030003000000000000000000000000000000000000000000000000000001000d00010000000001000000000100010200000101040202020100020100000303050003010000000a033204010000041e010005010000062a7f0006010000052b00810702000000280af6002901000a020000002cff00002d80000b010000002e01001601000000000d001001000000140000110100000415000001000a000400010002000000000002001e00010105002800000105003c000102006400040064ff010600000101040ac8000000000ac8010001000ac8020002000ac80300030000000000000000000000000000000000000000000000000000010c0000ffff01505a000000000404090000ffff01642800004d03010203ff00,sys.gcfg=0000000a0000000000000000000000000000000000000000000000000000000000000000000000010100000a000800000000000000000000000000000000000000000000000000000000000000000000:run:50,1:buttons:128 run:5,1 gyro:(-3141,6237,8768) run:20,1 buttons:1152 run:20,1 buttons:66688 run:2,4 axes:(11892,11302,20266,11846,7018,7090) run:2,4 gyro:(449,4901,-8493) run:5,1 host:5aa5a304010500000000000000000000000000000000000000000000000000ad run:5,20 gyro:(4123,2366,-6400) run:1,20 accel:(7788,-5633,5819) run:20,1 buttons:590976 run:2,20 buttons:0 axes:(11892,11302,11548,11846,7018,7090) run:12,20 host:5aa5a704010000000000000000000000000000000000000000000000000000ac run:8,1`
- Reference: `(None ((board 058081807f0230000000000000000000000000000000ffff 1) (grips 75 85 1) (board 058081807f0230000000000000000000000000000000ffff 45) (board 058081807f0230010000000000000000000000000000ffff 2) (board 058081ff7f0230010000000000000000000000000000ffff 1) (board 058081ff7f8230010000000000000000000000000000ffff 7) (board 058081ff7f0230010000000000000000000000000000ffff 25) (board 058081ff7f0230090000000000000000000000000000ffff 2) (board 058081807f0230000000000000000000000000000000ffff 1) (board 058081807f8230000000000000000000000000000000ffff 1) (board 058081807f0230000000000000000000000000000000ffff 17)) ())`
- Image: `(None ((board 058081807f0230000000000000000000000000000000ffff 1) (grips 75 85 1) (board 058081807f0230000000000000000000000000000000ffff 45) (board 058081807f0230010000000000000000000000000000ffff 2) (board 058081ff7f0230010000000000000000000000000000ffff 1) (board 058081ff7f8230010000000000000000000000000000ffff 7) (board 058081ff7f0230010000000000000000000000000000ffff 25) (board 058081ff7f0230090000000000000000000000000000ffff 2) (board 058081807f0230000000000000000000000000000000ffff 2) (board 058081807f8230000000000000000000000000000000ffff 1) (board 058081807f0230000000000000000000000000000000ffff 16)) ())`
- Commit: `8fad840`
- Why: As DV-65, in a case that `DIFF_RUNS=2000` adds.

### DV-69: a stopped macro of a damaged blob lets the frames rest

- Case: `load:v9 rich 1, 16=8c, 114=0a, 225=d9`
- Reference: `(0 bebc1ca9)`
- Image: `(0 04d33768)`
- Commit: `8fad840`
- Why: As DV-62, in a case that `DIFF_RUNS=2000` adds.

### DV-70: from flash, a version 10 mapping that the engine refuses gives way to the default one

- Cases: `flash:v10 (?:6 bindings|33 activators|17 macros|33 steps|source 24)`
- Reference: `\(0 \(32 5aa5a3010005[0-9a-f]{54}\) \(mbx Mp RlFail load\) 2954067c \(\)\)`
- Image: `\(0 \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx Mp RlFail load\) c35880cd \(\)\)`
- Commit: `f587292`
- Why: The cache accepts the record in both images and the engine refuses it. The factory image then runs no mapping at all, so the buttons do nothing until another profile is chosen or written. This image takes the default mapping, as in DV-8.

### DV-71: from the host, a version 10 mapping that the engine refuses is refused

- Cases: `upload:v10 (?:6 bindings|33 activators|17 macros|33 steps|source 24)`
- Reference: `\(\(\(32 5aa5a40000[0-9a-f]{56}\) [0-9a-f]{8} \(32 5aa5a40200[0-9a-f]{56}\)\) \(32 5aa5a30100[0-9a-f]{56}\) \(mbx U A4full r%u len=%u mbx Mp RlFail load\) 2954067c \(set dev_map_0 \d+ [0-9a-f]{8}\)\)`
- Image: `\(\(\(32 5aa5a40000[0-9a-f]{56}\) [0-9a-f]{8} \(32 5aa5a40204[0-9a-f]{56}\)\) \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx U A4full r%u len=%u\) 2954067c \(\)\)`
- Commit: `484c2d9`
- Why: The factory image answers OK and writes the record to flash, but its engine refuses it, and after a restart there is no mapping (DV-70). This image answers that the record is refused, as in DV-9.

### DV-72: from flash, a mapping that cannot be upgraded gives way to the default one

- Cases: `flash:(?:XMUL alone|v(?:0x[0-9a-f]+ rich 2|[6-9] rich 2 \+ gyro (?:14|22) target \d|[6-9] rich 1 \+ gyro (?:24 axes (?:0 1|1 4) invert \d|21 gates (?:0/1 0/2 0/3|2/1|0/24)|24 (?:without end|\+ 00|twice|\+ tilt))))`
- Reference: `\([23] \(32 5aa5a3010405[0-9a-f]{54}\) \(mbx Mp RlFail null\) 2954067c \(\)\)`
- Image: `\(0 \(32 5aa5a301000500b6003eb06aaa0{36}6121\) \(mbx Mp RlFail load\) c35880cd \(\)\)`
- Commit: `484c2d9`
- Why: The record has a gyro record without a version 10 form, high version bytes or nothing after the magic, and the host cannot store such a one. The factory cache then holds nothing, no mapping runs, and the profile is tried again on every pass. This image takes the default mapping, as in DV-8.

### DV-73: a run of motion samples with a jump that lasts

- Case: `imu_read:03000000000000000000000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000138800000000:03000000000000000000000000`
- Reference: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000e20400000000 000000000000e20400000000 000000000000e20400000000 000000000000e20400000000 000000000000e20400000000 000000000000e20400000000 000000000000e20400000000 000000000000e20400000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-74: a run of motion samples with a jump that lasts

- Case: `imu_read:0317710032177104b1001effe2:03e89117a317a304b1003cffe2:03b9b1e8c3177104cf001e0493:00b97f0034e89104ed003c0475:03b9b10002b9b1fb29f678fab1:03d12200028ad1fb47f678f0ed:00a24217738a9ffb29f696e729:03b9b3e8938a9ffb0bf6b4ebda:03b9e5e8938a6dfb29f696ebbc:038b05b9b38000fb0becd2e1f8:038b05b9b38032fb0bf183e216:03a276b9b38064f147f634e6c7:038000d1248064f5f8ec70dd03:008000d1248096f5f8e2acd33f:018000e8959807f5f8e2acc97b:038032e86397d5f5f8d8e8ce2c:0397a3e8319807f5dad8e8d2dd`
- Reference: `((b80b1900b80b2c010700f9ff 49f4d10bd10b2c010f00f9ff d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80b070000000000 d9dc62f4b80b000000000000 d9dc62f4b80b000000000000 d9dc62f4b80b000000000000 d9dc62f4b80b000000000000 d9dc62f4b80b000000000000 d9dc62f4b80b000000000000 d9dc62f4b80b000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((b80b1900b80b2c010700f9ff 49f4d10bd10b2c010f00f9ff d9dc62f4b80b330107002401 d9dc62f4b80b330107002401 d9dc62f4b80bcbfe9efdadfe 91e8010069c5d2fe9efd3cfc 91e8010069c5d2fe9efd3cfc dadc4af450c5c3feadfdf7fa f3dc4af437c5cbfea6fdeffa 83c5dadc00c0c3fe35fb7ef8 83c5dadc19c0c3fe61fc86f8 3bd1dadc32c052fc8dfdb2f9 00c092e832c07efd1cfb41f7 00c092e832c07efd1cfb41f7 00c092e832c07efd1cfb41f7 19c032f4ebcb7efd1cfb41f7 d2cb19f404cc77fd3af6b8f4) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-75: a run of motion samples with a jump that lasts

- Case: `imu_read:03d1200000ffce04b1000004b1:00a240d120173f04cfffe204cf:03b9b1d0ee173f04b1ffe20980:01b97fd120170d0493f61e0e31:01b9b1d120e82dfacffacf0e13:03b9b1d120e85ff10bfacf0df5:038ad1e891ffd0f10bfab112a6:03800000021741f5bcff6212c4:0080001773e861f5daff4412a6:0380002ee4e861ec16ff621757:0080002f16e82fe252ff621c08:0397712f16b94fe270ff621244`
- Reference: `((90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff000000000000 90e80000e7ff000000000000 90e80000e7ff000000000000 90e80000e7ff000000000000 90e80000e7ff000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((90e80000e7ff2c0100002c01 90e80000e7ff2c0100002c01 90e80000e7ff2c01f9ff6002 90e80000e7ff2c01f9ff6002 90e80000e7ff2c01f9ff6002 d9dc90e830f42c01f9ff6002 69c549f4e8ff43fcadfea904 00c00100a00b6ffdd9ffb104 00c00100a00b6ffdd9ffb104 00c00100a00b06fbd9ffd505 00c00100a00b06fbd9ffd505 00c00100a00b9cf8d9ff9104) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-76: a run of motion samples with a jump that lasts

- Case: `imu_read:000000ffce1771000004b1001e:001771173f2ee204b10962f65a:03e8912eb02eb009620962f63c:03e85f2ee2ffd00e130962f61e:03ffd02eb0d0f012c40944f600:03ffd04621d12212c40926f61e:01ff9e1741d12212c40dd7f600:03d0be2eb2a24212c40413fab1:01d0f02eb2a27412a608c4ff62:01e861ffd2b9e508e2ff00f59e:01e8930004b9b30d9303b1f580:00e8930004b9810d9303b1f580:00e8610004d0f20db103cfebbc:03e8930004d1240d93fa0bf06d:03e8611775e89503cffa0bf06d:03b98117a7b9b503cffa0bf04f:03b94f17a78ad503b1fa29e68b:01b9812f188b0703cffedae6a9:00b98146898b3903b1fedae68b`
- Reference: `((000000000000000000000000 000000000000000000000000 49f458175817580258028ffd 30f47117e8ff8403580288fd e8ff581778e8b104510280fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e885031d01b4fe e8ff102391e859020000e0ff 31f4ba0b4bf4f30083fe1cfc c1dcd30bdbdcf30083fe14fc a8dcd30b6bc5ec008bfea3f9 a8dcd30b6bc5ec008bfea3f9 a8dcd30b6bc5ec008bfea3f9) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 000000000000000000000000 49f458175817580258028ffd 30f47117e8ff8403580288fd e8ff581778e8b104510280fd e8ff102391e8b104490288fd e8ff102391e8b104490288fd e8ff102391e8b1040401adfe e8ff102391e8b1040401adfe e8ff102391e8b1040401adfe e8ff102391e8b1040401adfe e8ff102391e8b1040401adfe e8ff102391e8b1040401adfe e8ff102391e8640383fe1cfc 31f4ba0b4bf4f30083fe1cfc c1dcd30bdbdcf30083fe14fc a8dcd30b6bc5ec008bfea3f9 a8dcd30b6bc5ec008bfea3f9 a8dcd30b6bc5ec008bfea3f9) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-77: a run of motion samples with a jump that lasts

- Case: `imu_read:0000320032ffceffe2ffe2f63c:00000017a30000ffc4f61ef65a:03d1202f141771f600ec5aec96:00d1522f1417a3f5e2ec78ecb4:03e8c3468517d5fa93e2b4ecb4:00e8914685e8f5f0cfe765ecd2:01b9b14685e8c3f580e765ecd2:00b9b146b7e8f5f59ee783ecd2`
- Reference: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 000000000000000000000000 90e88a17b80b80fd17fb26fb 90e88a17b80b80fd17fb26fb 62f44223ea0ba5feadf82dfb 62f44223ea0ba5feadf82dfb 62f44223ea0ba5feadf82dfb 62f44223ea0ba5feadf82dfb) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-78: a run of motion samples with a jump that lasts

- Case: `imu_read:01ffceffce00000000001e0000:030000ff9c177104b1001e001e:010000ff9c2ee204b10000003c:03ffceff6a2eb0faed04b104ed:00ffce16db2e7eff9e04cffb29:03173f170dff9ef5da04cffb47:03173f16dbd0bef5bc04b1fb29:032eb02e4ce82ff59e0493ffda:012e7e2e7eb94ff5800944fff8:032eb02eb0b94ff580092604a9:012eb02eb0d0c0f5800908048b:0346212e7ea1e0f59e0908048b:035d922eb08000fa4f0908048b:005dc42eb08000fa4f092604a9:0375352eb09771f08b092604c7`
- Reference: `((000000000000000000000000 0000ceffb80b2c0107000700 0000ceffb80b2c0107000700 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817e8ff00000f00 e7ffb5ff5817000000000000 e7ffb5ff5817000000000000 e7ffb5ff5817000000000000 e7ffb5ff5817000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 0000ceffb80b2c0107000700 0000ceffb80b2c0107000700 e7ffb5ff5817bcfe2c013b01 e7ffb5ff5817bcfe2c013b01 e7ffb5ff581777fd3301d2fe 9f0b6d0b5fe86ffd2c01cbfe 5817261718f468fd2401f7ff 5817261718f468fd2401f7ff 58175817a8dc60fd49022a01 58175817a8dc60fd49022a01 10233f17f0d068fd42022201 c92e581700c094fe42022201 c92e581700c094fe42022201 9a3a5817b9cb23fc49023101) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-79: a run of motion samples with a jump that lasts

- Case: `imu_read:00ffce0032ffce04b104b104b1:03173f0032ffce0962faed0962:00e85f17a3ffceff9efaed0e13:00e891e8c3d0eeff9efb0b0e13:03b9b10034d0bcff80f14712c4:03b97f0066e82df5bcf1651775:03b9b1d186e82df5bcf1650db1:01d122d1b8e7fbebf8f1830d93:03e893d186ff6cf0a9f6341244:03e8c5a2a6ff6cf0a9f6341262:01e893a2d8ff3af55af652089e:01e893a30a16abeb96fb030d4f:030004a33ce7cbf047ffb40d4f:03ffd2a33ce799f065ffd2038b:03d0f28000e799f516ffd203a9:00d1248000b8b9f9c7ffb4038b:00e8958000b8b9fe780465083c`
- Reference: `((000000000000000000000000 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff2c01e8ff2c01 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000 9f0b1900e7ff000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ff5802bcfe5802 9f0b1900e7ffe0ff52fcb104 c0dc330017f46ffd5afcdd05 d9dcc3e817f46ffd5afc6c03 d9dcc3e817f46ffd5afc6c03 d9dcc3e817f42bfc8dfd9104 63f453d1b6ff2bfc8dfd9804 63f453d1b6ff2bfc8dfd9804 63f453d1b6ff2bfc8dfd9804 02009ed1e6f312fcedff5303 e9ff9ed1cdf31afcf5ffe200 79e800c0cdf346fdf5ffea00 79e800c0cdf346fdf5ffea00 79e800c0cdf346fdf5ffea00) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-80: a run of motion samples with a jump that lasts

- Case: `imu_read:030032d1201771001e001e0000:000032d120173f001ef65a0000:000064e891e85f001eec9604b1:000096e8c3e891f65aec960493:001807e8f5e891ec96e2d2facf:0018390066e8c3e2d2e2b4f10b:012faa0066e891e2d2e2b4f0ed:0300ca0066e891e2d2e296f0cf:0300fc0066e8c3d90ed8d2f0b1:03012ed186e891cf4add83f562:00012ee8f7b9b1cf2ce234f544:03d24ee929b9b1cf4ae234f544:01d21ce8f7b9b1cf2ce234f526:03e98d0068b9e3c568e6e5f526`
- Reference: `((190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b000000000000 190090e8b80b000000000000 190090e8b80b000000000000 190090e8b80b000000000000 190090e8b80b000000000000 190090e8b80b000000000000 190090e8b80b000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 190090e8b80b070007000000 7e00330062f444f635f62dfc 9700c3e849f4d3f361f759fd 9700c3e849f4d3f361f759fd 27e995f4d9dcd3f38df851fd 27e995f4d9dcd3f38df851fd c7f43400f2dc5af1baf94afd) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-81: a run of motion samples with a jump that lasts

- Case: `imu_read:011771ffce0032001e04b10000:00173f173f0000003c04cff63c:00e85f1771d120001e0980faed:03e891e891a24000000962ff9e:03e85fe891800004b10e13ff9e:01e891e85f977104cf0df5044f`
- Reference: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 49f449f420d100005802e8ff 30f449f400c02c018403e8ff 30f449f400c02c018403e8ff) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-82: a run of motion samples with a jump that lasts

- Case: `imu_read:03ffce0000d120f63c00000000:01ff9c0000d152f61e00000000:03d0bc0032d184f61ef63c0000:03d0ee0032e8f5f61ef65a001e:03e85fd1520066f600f63c04cf:03e891d12017d7f600f65a0980:03e8c3d1201809ec3cf63c099e:03b9e3d152183bec1ef65a0e4f:00b9e3d152183bec3cf65a0e6d:03b9b1e8c3183bf0edf6780e8b:038ad10034183bf10bfb290e6d:038ad117a52facf0edffda0e6d:008ad117d72face729f6160e8b:038b0317a500ccdd65f61604c7:008ad117a500fedd83f5f804e5:018ad117d7d21edda1f61604e5:03800017a5e98fe252f6160996`
- Reference: `((e7ff000090e88ffd00000000 e7ff000090e88ffd00000000 e7ff000090e88ffd00000000 77e819007bf488fd97fd0700 30f4a9e8330080fd8ffd3301 49f490e8eb0b80fd97fd6002 62f490e8040c0ffb8ffd6702 f2dca9e81d0c08fb97fd9303 f2dca9e81d0c08fb97fd9303 d9dc62f41d0c3cfc9efda203 69c51a001d0c43fccbfe9b03 69c5d20bd6173cfcf7ff9b03 69c5d20bd6173cfcf7ff9b03 69c5d20bd6173cfcf7ff9b03 69c5d20bd6173cfcf7ff9b03 69c5d20bd6173cfcf7ff9b03 69c5d20bd6173cfcf7ff9b03) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((e7ff000090e88ffd00000000 e7ff000090e88ffd00000000 e7ff000090e888fd8ffd0000 77e819007bf488fd97fd0700 30f4a9e8330080fd8ffd3301 49f490e8eb0b80fd97fd6002 62f490e8040c0ffb8ffd6702 f2dca9e81d0c08fb97fd9303 f2dca9e81d0c08fb97fd9303 d9dc62f41d0c3cfc9efda203 69c51a001d0c43fccbfe9b03 69c5d20bd6173cfcf7ff9b03 69c5d20bd6173cfcf7ff9b03 82c5d20b66003cfcf7ff9b03 82c5d20b66003cfcf7ff9b03 82c5d20b66003cfcf7ff9b03 00c0d20bc8f495f886fd6502) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-83: a run of motion samples with a jump that lasts

- Case: `imu_read:03ffce1771177104b10000001e:03000017a3173ffaed04b1001e:03ffce17711771fb0b0493f65a:01ffce173f17a3fb0b0475f678:030000173f17d5f1470475f678:03d120173f2f46e7830493f696:00a240e85f46b7ec3404b1ecd2:038000ffd04685ec1604cfecb4:038000000246b7f0c704b1ecb4:038000003446b7f0e5faedecb4:01800000345e28f0e5ff9eecb4:03800000665e5af0c7044fec96:03803200345e5af0a9046decb4:00800017a575cbf55afaa9ecb4:03800017d775fdfa0bfac7ecb4`
- Reference: `((e7ffb80bb80b2c0100000700 0000d10b9f0bbcfe2c010700 e7ffb80bb80bc3fe240197fd e7ffb80bb80bc3fe240197fd 00009f0bea0b52fc1d019efd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba3170dfb0000d2fe 90e89f0ba31739fc0000feff 90e89f0ba31765fd00000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((e7ffb80bb80b2c0100000700 0000d10b9f0bbcfe2c010700 e7ffb80bb80bc3fe240197fd e7ffb80bb80bc3fe240197fd 00009f0bea0b52fc1d019efd 90e89f0ba317e1f92401a6fd 90e89f0ba317e1f92401a6fd 90e89f0ba31706fb33012dfb 00c001005b2332fc2c012dfb 00c01a005b233afcbcfe2dfb 00c01a005b233afcbcfe2dfb 00c033002d2f32fc130126fb 19c01a002d2f2bfc1b012dfb 19c01a002d2f2bfc1b012dfb 00c0eb0bfe3a83feb2fe2dfb) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-84: a run of motion samples with a jump that lasts

- Case: `imu_read:00d12000320032ffe2f63c04b1:03d1200032d1520000f65afaed:03d1200064a2720000f678f129:01e8910032a24004b1ecb4e765:0300020064a2400962ecb4e765:03003417d580000962ecd2e783:03003417d580000962ecd2e783:0300662f468000ff9ef183ec34:03d1862f468000ff80f1a1f0e5:00d1b846b78000ff62f183f0e5:03d1865e288032ff44f1a1f103:03e8f75e288000ff62f652f0e5:01e8c55e2880320413f670e721:03b9e55e5a800008c4ecace703:03d1562f7a800008c4ecacdd3f`
- Reference: `((000000000000000000000000 90e81900a9e8000097fdbcfe 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d10000cafe77fd 90e8320039d10000f6ffa3fe 90e8320039d100000000cfff 90e8320039d1000000000000 90e8320039d1000000000000 90e8320039d1000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 90e81900a9e8000097fdbcfe 90e8320039d100009efd4bfc 90e8320039d100009efd4bfc 90e8320039d158022dfbdaf9 1a00ea0b00c0580235fbe1f9 1a00ea0b00c0580235fbe1f9 3300a31700c0e8ff61fc0dfb c3e8a31700c0e0ff69fc3afc c3e8a31700c0e0ff69fc3afc c3e8a31700c0d1ff69fc41fc 7cf4142f00c0d9ff95fd3afc 7cf4142f00c0d9ff95fd3afc 7cf4142f00c031022bfbc1f9 abe8bd1700c031022bfb50f7) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-85: a run of motion samples with a jump that lasts

- Case: `imu_read:0300001771d120f63cffe2f63c:000032e891a240f61effc4f61e:03d152b9b1a20ef63cffc4f63c:03a272d1228000faedffc4ec78:01a2a4d1548000faed0475e2b4:038000e8c58000f129fab1e765:03977100369771e765ff62e765:01800017a7973fe783ff80e747:0380321775970de7a1f5bce765:0380001775973fe783fa6dec16:0380321775aeb0ec34ff1ef0c7`
- Reference: `((0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e8bbfe0000bbfe 0000b80b90e8e7ff0000e7ff 0000b80b90e8000000000000 0000b80b90e8000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf9ff8ffd 0000b80b90e88ffdf1ff8ffd 39d191e800c0bcfef1ff1efb 39d191e800c0bcfef1ff1efb 00c063f400c04bfcadfedaf9 b9cb1b00b9cbdaf9d9ffdaf9 b9cb1b00b9cbdaf9d9ffdaf9 19c0ba0b87cbe9f96ffddaf9 00c0ba0ba0cbe1f99cfe06fb 19c0ba0b58d70dfbc8ff32fc) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-86: a run of motion samples with a jump that lasts

- Case: `imu_read:0100321771ffceffe200000000:030064173f173f0000f63c001e:0000641771e85f001ef65a0000:0317d51771b97f0000f678ffe2:001807173f8a9f0000ecb4ffe2`
- Reference: `((000000000000000000000000 32009f0b9f0b00008ffd0700 32009f0b9f0b00008ffd0700 32009f0b9f0b00008ffd0700 32009f0b9f0b00008ffd0700) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 32009f0b9f0b00008ffd0700 32009f0b9f0b00008ffd0700 32009f0b9f0b00009efdf9ff 32009f0b9f0b00009efdf9ff) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-87: a run of motion samples with a jump that lasts

- Case: `imu_read:00177100321771f63cf63c001e:032ee20000e891f63cfaed0000:032f140032b9b1faedfb0b04b1:0346850000b9e3fb0bfb290493:0046850000b9b1faedfb0b0475:005df6ffce8ad1faedfaedfab1:017567ffce8000faedff9efab1:034687ffce8000faedf5dafa93:015df8ff9c8000fb0bf5f8fa75:032f18ffce8000faedf5f8f0b1:002ee6ffce8000fb0bf616e6ed:03000600008032f147ec52e6ed:01ffd4ffce8000f147f103e70b:00ffd4d0ee9771f129e73febbc:01ffa2d0bc9771f129dd7bf06d:03ff70d0eeaee2f5dae22ce6a9`
- Reference: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 7117000049f48ffdbcfe0000 8a171900d9dcbcfec3fe2c01 42230000f2dcc3fecbfe2401 42230000f2dcc3fecbfe2401 42230000f2dcc3fecbfe2401 42230000f2dcc3fecbfe2401 42230000f2dcbcfe77fda5fe 42230000f2dcbcfe77fda5fe 8c17e7ff00c0bcfe7efd2dfc 8c17e7ff00c0bcfe7efd2dfc 8c17e7ff00c052fc15fbbcf9 8c17e7ff00c052fc15fbbcf9 8c17e7ff00c052fc15fbbcf9 8c17e7ff00c052fc15fbbcf9 8c17e7ff00c077fd8bf8abf9) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-88: a run of motion samples with a jump that lasts

- Case: `imu_read:00d120d120d120f63c0000f63c:01d0eed120d120faed001efaed:03d0eed120d120f129f65afacf:00d0eed0eed120f129fb0bfab1:01d120d0bcd152f5dafaedfa93:00d152d0eea272f5bcfaedf0cf:01d152d0eea272fa6dfb0bf0cf:03d184d0eea240ff1efb0bf0b1:01d1b6d120a272ff00ffbce6ed`
- Reference: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 000000000000000000000000 77e890e890e84bfc97fdb4fe 77e890e890e84bfc97fdb4fe 77e890e890e84bfc97fdb4fe 77e890e890e84bfc97fdb4fe 77e890e890e84bfc97fdb4fe c2e877e820d1c8ffc3fe2dfc c2e877e820d1c8ffc3fe2dfc) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-89: a run of motion samples with a jump that lasts

- Case: `imu_read:031771ffced120f63c000004b1:032ee2d0eed0eef63c04b104b1:032ee2d120d120f61efaed0962:012eb0a240d152ec5afb0b0980:032e7ea240a272ec5af147ffbc:032e4ca240a240e296f165f5f8:01ff6c8000a20ee747f147f5da:03ff3a8032a20ee729f165f5da:03ff0880008000e70bf183f5f8:00167997718032e729f165ec34:03164797718000e729f165ec52:002db897718000e747f147ec52:002d86aee28000e747f147ec52:032db8af148000e729f147e28e:012dea80349771e747e783e28e:03ff0a800097a3e747ec34e270:01d02a800097a3ebf8f0e5e721:03cff8800097a3e234e721e73f:00e76997718000e216e73fe73f`
- Reference: `((b80be7ff90e88ffd00002c01 711777e877e88ffd2c012c01 711790e890e888fdbcfe5802 711790e890e888fdbcfe5802 3f1720d139d117fb52fcefff 261720d120d1a6f85afc7efd 261720d120d1a6f85afc7efd 261720d120d1a6f85afc7efd 261720d120d1a6f85afc7efd 261720d120d1a6f85afc7efd 230bb9cb00c0cbf95afc15fb 230bb9cb00c0cbf95afc15fb 230bb9cb00c0cbf95afc15fb dc168ad700c0cbf952fca4f8 dc168ad700c0cbf952fca4f8 dc168ad700c0cbf952fca4f8 dc168ad700c0cbf952fca4f8 dc168ad700c0cbf952fca4f8 dc168ad700c0cbf952fca4f8) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((b80be7ff90e88ffd00002c01 711777e877e88ffd2c012c01 711790e890e888fdbcfe5802 711790e890e888fdbcfe5802 3f1720d139d117fb52fcefff 261720d120d1a6f85afc7efd 261720d120d1a6f85afc7efd 261720d120d1cbf95afc77fd 84ff00c000c0c3f961fc7efd 84ff00c000c0c3f961fc7efd 230bb9cb00c0cbf95afc15fb 230bb9cb00c0cbf95afc15fb 230bb9cb00c0cbf95afc15fb dc168ad700c0cbf952fca4f8 dc168ad700c0cbf952fca4f8 dc168ad700c0d2f90dfb9cf8 dc168ad700c0d2f90dfb9cf8 dc168ad700c08df8c9f9d0f9 dc168ad700c08df8c9f9d0f9) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.

### DV-90: a run of motion samples with a jump that lasts

- Case: `imu_read:0100321771ffcef63cffe2ffe2:0000001771d0eef61e0000ffc4:0017712ee2d0bcf61e0000ffe2:01173f2ee2a1dcec5a001e0493:03170d0002a1dcf10b003c0944:03173f0002a1aaf0ed04ed0962:01e85f0002b91bf0ed04ed0962:03e82d0034b91be72904ed0944:01ff9e17a5b91be74704cf0962:01ffd0e8c5b94de74704b10962:031741e8c5b91bebf809620980:03e861e893b8e9ebf809800962:01b981e861d05ae2340e310944:00d0f2e861d05ae2520e310962:01d124b981a17ad88e12e20980:03d0f28aa1a1acceca1300ffbc`
- Reference: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Image: `((000000000000000000000000 000000000000000000000000 000000000000000000000000 000000000000000000000000 860b0100eed043fc0f005102 9f0b0100d5d03cfc3b015802 9f0b0100d5d03cfc3b015802 9f0b0100d5d0cbf93b015102 9f0b0100d5d0cbf93b015102 9f0b0100d5d0cbf93b015102 a00b63f48edcfefa58026002 31f44af475dcfefa60025802 31f44af475dcfefa60025802 31f44af475dcfefa60025802 31f44af475dcfefa60025802 31f44af475dcfefa60025802) ((read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13) (read 139 13)))`
- Commit: `5f98775`
- Why: The factory image compares each sample with the last one it accepted, so after a large change that lasts it rejects every sample that follows: the accelerometer stays at its old reading and the gyro decays to zero. This image drops a single jump, accepts one that the next sample confirms, and accepts the fourth ready outlier whatever it holds.
