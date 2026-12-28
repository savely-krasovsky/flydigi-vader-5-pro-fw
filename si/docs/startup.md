# Reset and application startup

[SI 3.6.0.5](../README.md)

## Reset and ROM handoff

The [reset entry](../system/reset.S) switches from the loader stack to the
interrupt stack and uses PI32v2 REP blocks to clear BSS and copy the RAM
image. The [reset test](../tests/diff/test_diff_reset.py) starts each CPU with dirty RAM,
checks both ends of the cleared area and stops on entry to the kernel.
For the layout link, the RAM image comes from the ELF load segments
at their physical flash addresses. The [flat image](building.md#layout-image)
provides the zeros for sections with no load bytes of their own.
The component link has no reset vector.

The reverse handoff to BR23 ROM also runs from RAM. It disables the MMU,
changes the peripheral divider and calls the ROM flash suspend service.
The two stacks, 228-byte workspace, SPI port and boot arguments agree
with the labels in the SDK's `cpu/br23/tools/rom.lst`. The assembly
switches stacks and clears the register file before returning through
RTI. Tests enter this routine directly and stop at the ROM entry. They
check both guards around each area and the 24 MHz oscillator argument.
No ROM code is included in the build.

The [boot contract](../tests/boot_contract.py) checks all allocated ELF
sections against the flat file. The 14,518-byte data area at RAM
`0x28de..0x6193` matches the reference after resolving the registered
callback and descriptor addresses. The reference layout checks the data
directly. Four USB DMA buffers occupy the 474 bytes between the cleared
BSS and the heap. The test fills these buffers and the interrupt table
with nonzero data before reset. The loader model supplies only seven
mask ROM services through their two aliases.

At the first input service, SI has installed 16 handlers. The test
compares all 64 vector slots, enable bits and priorities. USB attachment
adds IRQ 9 and switches the system clock from 96 to 192 MHz. The 100 Hz
scheduler reload doubles from 960,000 to 1,920,000. Timer 1 retains its
12,000 reload and Timer 3 retains the 1,600 value set at ADC startup.
These checks cover the programmed registers in the simulated clock model.

The [battery scan](../tests/adc_cycle.py) drives the installed ADC and
Timer 3 handlers during two consecutive 10 ms input periods around USB
attachment. With a divide-by-four prescaler and peripheral rates of 32
and 64 MHz, this gives 50 conversions followed by 100. Each conversion
finishes before the next timer interrupt in the model. The test checks
the PMU input selector, the two eight-sample histories and the voltage
added by the input task. One reference reading follows the first battery
sample, then one per 20 battery readings. The system still runs at
192 MHz when the [charger test](../tests/charge_cycle.py) observes USB
release. Analog settling time and physical voltage accuracy remain untested.

## Cold boot and board services

The [cold boot test](../tests/diff/test_diff_startup.py) continues through page and
stack allocation, the [clock tree](../driver/clock_plan.c), hardware debug
bounds and both timer sources. It follows the first RTI into `systimer`
and the context switch to `app_core`. It checks the scheduler and page
tables before comparing exception entry and the P33 reset request. The
exception assembly saves both stack pointers, special registers and the
interrupted register set. The board does not return from this handler.

The BR23 [startup tables](../reconstruction/init.ld) run in a different
order from their placement in flash. After the version check, the
[board](../system/startup.c) runs three system services and the storage
initializer. [Device startup](../system/device.c) visits one charger. The
application samples its online flag and selects LDO15 for either state.
It then visits the general, module and late initializers, in that order.
All three ranges are empty on this board. The loop order follows
`app_task_init` in the SDK's `system.a(init.o)` and the indirect calls in
the 3.6.0.5 image. [Link tests](../tests/test_layout.py) check each boundary
and the callback addresses in execution order. In `.early.initcall` the
native radio defaults precede the event and SDFILE callbacks from the
merged LTO object.

The [HID startup code](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/apps/hid/version.c#L4-L16)
runs the SDK [version loop](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/generic/version.h#L119-L129).
The loop passes a print flag of `1` to each registered function. The factory image has one pointer
at `0x1e2cb1c`, between the [filesystem and initcall tables](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_text.ld#L22-L37).
It points to the six bytes at `0x1e2bb1a`. The BR23 `system.a` archives
from [00efdd41](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/liba/br23/system.a)
and [fdc018de](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23/liba/system.a)
both emit those bytes for `sdfile_version` and register it in `.lib_version`.
With logging disabled, both flag values return `0x020000` (SDFILE 2.0.0).

[Board startup](../tests/diff/test_diff_board_start.py) continues on the task stack with
a synthetic SDFILE volume and SPI0 device. At the entry to `app_core` the
test runs the recovered initialization sequence through wake pin setup.
It checks five debug port configurations, including the extra PB1/PB2
write, and the system event task blocking on its first message.

The [SDFILE setup](../storage/sd_mount.c) reuses the bootloader flash mapping.
The [directory tests](../tests/diff/test_diff_boot.py) vary the app size and VM record
position. A terminal entry named `vm` still requests a reset. The test
stops on the P33 write and checks that the VM partition is untouched.
All three service pointers and the full startup function now match.
The first case-insensitive match wins when the directory repeats a name.
The [path parser](../storage/sd_path.c) counts only invalid CRCs against its
32-entry retry budget. The [write path](../storage/sdfile.c) checks every
requested byte against the mapped NOR contents before issuing any write.
The [tests](../tests/diff/test_diff_vfs.py) include a zero-length request and a prefilled
mount descriptor. SDFILE writes just the three letters and terminator of
each volume label. The resource volume starts in zeroed heap storage.

## Application task

The [application task](../system/app_task.c) contains the board setup,
[power](../driver/power_setup.c), [ADC trim](../driver/adc_start.c) and record
loader after link-time optimization. The 2,058-byte task matches as a
whole. The [stage tests](../tests/app_stages.py) enter the same inline
regions in both executables. The board and ADC tests continue directly
from reset through the service tables. Separate settings fixtures start
at the board callback installation or at the record parser with the live
registers from the preceding stage.

Both versions of `app_core` reserve 320 bytes on entry. The application
task in the SDK's `system.a(init.o)` uses a 32-word inbox. The remaining
space holds the configuration parser's 128-byte name buffer and separate
record temporaries. The [configuration test](../tests/diff/test_diff_user_config.py)
checks their offsets at the record reader. A short positive read of the
AEC or LRC record leaves bytes beyond the returned length untouched.
The test varies the previous stack contents to expose these bytes.
It also overwrites the RF power byte after the first store of level 10.
When record 601 is missing the board writes the default and then the
fixed limit. An empty or present record only triggers the fixed limit.

The [board test](../tests/diff/test_diff_board_start.py) checks each saved stack
pointer against its reservation. It compares all four pointers, the page
tags in place and every allocated heap page. The first 480 virtual pages
hold task stacks and can contain return addresses specific to each link.
The test compares their mappings, leaving stack contents to the
[context tests](../tests/diff/test_diff_context.py).

The [dongle and idle applications](../system/apps.c) each register a writable
32-byte record using [`REGISTER_APPLICATION`](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/app_core.h#L35-L54).
The [BR23 linker](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/system_lib_data.ld#L79-L83)
collects the records in `.app`. [Startup](../system/app_start.c) initializes
the list node in each record and requests `dongle` by name. The [SDK idle
example](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/apps/hid/app_idle.c#L62-L72)
also starts in the destroyed state and supplies both transition and event handlers.

The [application test](../tests/diff/test_diff_application.py) runs the boot path through
`app_core` to the first `dongle` transition. The core initializes the
[ADC](../driver/adc_start.c), loads the [user records](../storage/user_config.c),
starts the charger and registers a system event listener. A separate
lifecycle test supplies the results of the dongle transition so that it
can force a failed pause or resume. It checks the active application list,
message completion, and all 256 charge event codes. The application
posts the OTG connection before publishing the input status. For a
keep event it publishes the status first, then posts the disconnection.
The test samples both transitions on entry to the queue and compares
all twenty bytes of each notification, including the unused bytes.

The [startup path](../system/app_start.c) also supports requests from other
tasks. A scheduler fixture checks the four words sent from a five-word
buffer. It advances the shared request sequence while the caller sleeps
and verifies that retries and cancellation use the updated value.

## Dongle transition and user task

The [dongle boot test](../tests/diff/test_diff_dongle.py) continues from reset to the
first gamepad service call on tick eight. It runs the scheduler, record
stores, radio setup, controller mailbox handshake, SPI1 initialization
and [mapping index](../profile/mapping.c). The emulator supplies peripheral
responses and raises a tick interrupt when the CPU idles. The test checks
the radio exchange areas, board state, I/O sequence and both directions
of HCI traffic for pairing and reconnect in four modes. It checks relocated
callbacks against their symbols in each build. Switch reconnect and Xbox
pairing are still waiting on delays in the startup sequence at this point.

The [frame test](../tests/loop_io.py) then clocks four Main requests into
SPI1 using the live interrupt vectors and task stacks. It follows each
input through ten service iterations and SPI2 LED transfers. The eight
mode and action combinations cover 320 frames. The differential suite runs
another 40 frames after a cold start without oscillator or RF trims. After the first gamepad call, different
stack depths can change the number of MMU page transfers. For each
switch the test checks the frame bounds and the sequence of MMU control
accesses required by that CPU's saved pointers. It compares the resulting
task order and the other peripheral events directly.

This path uses synthetic records. The RF trim lives in VM record 93.
The oscillator offset belongs to the second fixed slot in `btif`, beside
the Bluetooth address. The tests check the calibrated flag as well as the
offset because the default offset is also zero. When both records are
missing, the [measurement model](../tests/diff/test_diff_radio_measure.py) supplies
I/Q readings and sample DMA on the scheduled task's stack. The test checks
the trim checksum and the full record appended to the emulated flash
before comparing host startup and input frames.

The [dongle transition](../link/dongle.c) includes the [Main bus startup](../link/bus_start.h)
and the two [USB pad](../driver/usb_pad.h) configurations. This single
1,476-byte routine matches the original. Its writes set up the SPI port,
chip-select interrupt and command callbacks before the first report.

The isolated transition test also checks the separate settings and stick
calibration buffers. The [stage tests](../tests/dongle_start.py) stop at
calls inside the 188-byte transition frame. They use the return PC and
registers computed by each image to test profile loading and the SPI
setup independently.

The boot test reaches the first mailbox wait and delay in
[user_main](../link/user.c) before dispatching
the host. The [message tests](../tests/diff/test_diff_user_task.py) separately observe
the gamepad, render and random page requests at their call boundaries.
They exercise battery hysteresis, charge debounce, indicator timing,
update pauses and Switch reconnects. During a Switch search the mask
moves between 1 and 8. The test follows a full cycle, including the
transient 16 and 0 before the mask and direction change at either end.
A link notification six, seven or eight PI32 instructions after the
indicator time update can advance the Switch mask instead of taking
the linked or idle path. The tests inject the notification on both sides
of each sample. The [indicator refresh](../lighting/indicator.c) runs on
opposite blink edges for low battery and charging. Wake mode still reads
the shared indicator byte. In idle mode SI reads both charge bytes before
testing the blink interval. The later debounce step samples the charger
again. A Switch retry reads the disconnect flag on every countdown tick,
so the radio can arm a new delay before the countdown expires.
The page workspace occupies eight bytes above the inbox. Only its first
six bytes are used.

## Pausing input and reconnecting

The [serial update](../bluetooth/serial.c) can pause input while USB stays
configured. The user task treats any nonzero pause byte as active, while
[direct USB sends](../usb/endpoint.c) check for exactly 1. The USB idle
state is separate. A write request on the LE serial profile resets the
pause counter. Each paused iteration waits one scheduler tick, checks
the flag and waits two more ticks before incrementing the counter.
The [scheduled test](../tests/diff/test_diff_input_loop.py) starts with input paused
and no transfer in progress. After 101 iterations with no new writes
the flag clears. This takes 303 interrupts at 100 Hz. A Main sample arriving
during the last iteration still gets its SPI reply. Its controls appear
in the first XInput reports on the next tick.
A peer update can split the reversed address after its first two bytes.
On a reconnect tick SI samples the disconnect and peer bytes in that
order, even with a disconnect pending. A request arriving during the
100-tick period check takes effect on a later tick. When due, the task
reads the page flag and then the mode. Switching to Flashplay between
those samples blocks the call. Tests count instructions from the
[reconnect timer](../link/reconnect.c) update to gamepad dispatch, including
the 600-tick boundary and timer wraparound. The Bluetooth callback is
hooked. The branch after rendering can still delay the next mailbox
post by one instruction.
The [battery tests](../tests/diff/test_diff_battery.py) run each task from its entry
to the motion sampler. A missing ADC reference
makes the BR23 divider return zero. The [scan tests](../tests/diff/test_diff_adc.py)
check the eight-sample history and 16-bit sum for every channel.

## First boot and persisted state

On an empty VM, several startup reads leave their destination
untouched. The factory code then consumes old stack bytes, including for
peer history and host selection. The [peer history test](../tests/diff/test_diff_profiles.py)
seeds both stacks identically at entry and checks all 383 read lengths.
The routine copies all ten slots even on a zero-length read. The settings
test also observes the stored startup option and rumble profile before SI
overrides both. The last Classic peer, list of four peers and profile
selection share a buffer in [startup](../link/dongle.c). A missing mode can
therefore select a host using the first bytes of a previous read. The tests
check truncated records with three stack fill patterns.

The [address writer](../storage/address.c) uses 56 bytes of task stack,
including the saved registers. File lookup runs below this frame.
[Storage tests](../tests/diff/test_diff_storage.py) check the depth at file open and
the encoded header at write time. SI later copies saved return addresses
and pointers from this stack as peer data. The [application
linker](../reconstruction/application.ld) preserves the corresponding RTC,
VM, interrupt and scheduler entries. On restart, the unwritten buffer for
record 119 also contains the file mode string pointer at byte 22 and a
return address in `sd_open` at byte 34.

On save, [profiles_save](../storage/profiles.c) writes the last peer and
selection through one 22-byte buffer. Only its first four bytes change
between the two writes. SI then samples the live mode and alternate flag
to update one of four Classic slots. A callback changing the mode can
therefore select a different slot from the one named in the saved profile.
The profile tests observe both writes and switch the active mode between
them and the slot update.

The [empty-store test](../tests/first_boot.py) in `compare-image` erases
both VM banks, the two address slots and the configuration fallback in
simulated flash. SI formats the VM and stores the measured trim in record
93. A fresh CPU then starts with only the NOR contents retained. It reuses
the trim without repeating the measurements. The oscillator offset in
slot 110 remains absent. Only the JEDEC ID read repeats over SPI0 and the
entire simulated NOR stays unchanged on restart.

On each boot, breakpoints capture the caller buffers before and after
the failed reads of records 104, 116, 119 and 120. Both builds must place
the LE and Classic buffers 990 and 598 bytes below the top of the
application task stack. The test compares all 496 bytes verbatim, the
controller copies, the observed RAM and peripheral state, four SPI
transfers to Main and forty input frames on each boot. Without a startup
request the host has not opened by the first input service.

## Interruption and power loss

Three additional starts use NOR snapshots taken after SPI0 reports ready
during the first boot. A restart after the VM bank marker or the address
write reaches the same NOR contents as an uninterrupted boot. If only the
header of record 93 was written, SI collects into the spare bank and
measures again. The two banks trade places and all other bytes agree.
These checks stop at the first input service and cover power loss between
completed operations. The model does not simulate interrupted programming
within a NOR command.

The [power button test](../tests/power_button.py) continues the complete
restart. Main sends Home in bit 27 of two SPI reports and releases it in
the third. SI maps it to bit 16. The test then drives PA15 low separately
for 18 samples. The last sample requests power-off with a delay of 80.
The two tasks have priority 5. The earlier start request stays first in
the queue of `btmainstack`, then `user_main` takes its tick before
`btmainstack` takes the power-off request and advances the delay to 81.
The test observes the stop signal, the user task posting and consuming
its stop message, the P33 wake settings and the first PMU power-down
write. NOR remains unchanged. The physical connection to PA15 and the
time to lose power have not been measured.

## Identification and USB startup

A second path continues the initial boot with the ordinary
[IDENTIFY request](../../main/display/board_client.c). The test supplies
[Main's version and model](../../main/system/device.c), 7.2.2.8 and
`0x82`, with a synthetic serial. SI replies with 3.6.0.5. It replaces
the default model `0x80` in RAM and programs the four-byte header and
32-byte body of VM record 21 over SPI0. A fresh CPU restores the model.
The serial stays in RAM only. Probing again with the same model issues
no storage request and leaves SPI0 idle.

The [USB startup test](../tests/usb_start.py) then raises the two P33
comparators. SI attaches USB and allocates the 688-byte workspace and
endpoint table. A simulated host drives IRQ 9 using the masks set by SI.
It reads the default Switch identity `057e:2009`, configuration and HID
report descriptor. The test follows Main directions to EP1 IN and an
EP2 OUT vibration request back to Main. Both images report a motor level
of 204 on the next SPI exchange and preserve NOR.

If power is removed after the model header has been programmed, the
following startup copies the complete 24-byte trim record into the spare
bank before erasing the original bank. SI keeps the measured trim and
uses its default model until Main sends IDENTIFY again. After that retry
the NOR contents match an uninterrupted sequence with the two VM banks
exchanged. A further restart loads the model from the second bank.
