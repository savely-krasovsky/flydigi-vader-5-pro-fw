# Kernel and heap

[SI 3.6.0.5](../README.md)

## Lists and queues

[System](../system/) includes the intrusive task lists and static queue layout.
The RTOS critical section issues a PI32v2 synchronization barrier after
masking interrupts. Tests check cursor movement, duplicate priorities,
the end marker, links in both directions and the fifth queue argument on
the target stack. The scheduler has eight ready lists, two delay lists
for tick rollover and a separate pending list. The [BR23 task slots](../system/scheduler_state.c)
keep the running task distinct from the one selected for the next switch.
The [boot copy](../reconstruction/data.ld) checks both task slots and the
scheduler state size. The [RAM script](../reconstruction/ram.ld) checks the
list addresses and total size. The tests compare the selected
task, wait and timeout state, preemption flag and software
interrupt request. Scheduler unit tests can acknowledge SWI 0 at the switch
boundary. The [context tests](../tests/diff/test_diff_context.py) deliver the tick and
SWI 0 interrupts through the actual vectors, then run until the CPU returns
to a task. They cover time slicing, a blocking wait with both timeout and
post, and priority inheritance. The LED startup delay is still modelled
separately.

The [kernel](../system/context.h) keeps its list, queue, mutex and task
services in one contiguous RAM section. In the factory layout this covers
`0x1254` through `0x2647`. The application core and mass storage worker call
`application_wait`. The Bluetooth, update and input workers call `task_wait`.
Both are short branches to the same [mailbox reader](../system/message.c).
The interrupt reader wakes blocked senders as soon as space becomes
available. A queue lock defers the wakeup itself, while a scheduler
suspension moves the awakened task to the pending list until resume.

The task and interrupt queue senders share the same payload copy. At the
ROM copy entry the task sender uses 76 bytes of stack, the IRQ sender 36.
The [queue tests](../tests/diff/test_diff_kernel.py) check both depths. Even nonblocking
task sends retain the timeout state of the general wait loop.

The [mailbox pressure test](../tests/mail_pressure.py) runs two senders
against a full controller queue. Both retry at tick 0xffffffff and again
at tick 1. With three words free, the shorter record passes the longer
one. The test checks both preserved argument frames and reads all 44
records in FIFO order across the counter wrap.

## Idle and sleep

The [idle tests](../tests/diff/test_diff_idle.py) start the scheduler, enter the first
configured task, delete it and check reclamation by the idle thread. The
CPU executes its idle instruction and services the watchdog on wakeup.
The tick suspend and resume callbacks use a 100 Hz clock. The original
resume path multiplies the entire sleep duration by the clock rate with
32-bit wraparound. An indefinite sleep reuses the last cycle adjustment.
The tests check these effects against MMIO writes and all three counters.

The [sleep tests](../tests/diff/test_diff_power_cycle.py) exercise the actual client
list, scheduler, PMU timers, board pins, [USB controller](../usb/controller.c)
and flash shutdown together. While the serial flash controller is off,
the trace must stay in internal RAM. A 30-tick request at 32,768 Hz gives
9,830 counter cycles. SI converts this back to 299,987 microseconds and
advances 29 ticks. On early wake it reads the elapsed count instead.
The tests supply oscillator, comparator and counter values. They cannot
establish electrical timing or current consumption.

A scheduled test delays `sys_event` for 30 ticks. The first tick wakes
the idle thread, leaving 29 ticks until the event deadline. At 32 kHz
the sleep callback advances the clock to tick 30, but only the next
tick interrupt wakes the task at tick 31. At 32,768 Hz conversion to
whole cycles leaves the clock at tick 29, and the task runs at tick 30.
The test also releases PA15 during sleep and follows the second sleep
interval. A simulated PMU expiry while flash is off stays pending until
the scheduler resumes.

## Virtual memory and interrupts

The [MMU driver](../driver/mmu.c) manages 941 physical pages in two RAM
extents. [Startup](../system/kernel.c) rounds the extents inward to leave
the interrupt vectors and translation table untouched. Following the
[BR23 RAM layout](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/cpu/br23/sdk_ld.c#L434-L445),
the driver places its 1,536 page tags in `.mmu_tlb_segment`. The [linker](../reconstruction/ram.ld)
aligns the table to 16 KiB at 0x2c000. The upper heap begins
after the table and ends before the 128 bytes of bootloader update state.
The first extent supplies 838 pages and the second supplies 103.
The memory tests enter the real
kernel on both CPUs and stop at the first interrupt stack guard fill.
A second entry must preserve an existing mapping without writing the
MMU registers. The tests also check both bitmap levels, each table entry,
the order of MMU writes and transfers between virtual stack ranges.

The BR23 SDK's `vcopy_` in `vmalloc.c.o` moves page tags in a PI32v2
REP block. [Hardware measurements, group 12](https://github.com/jvitkauskas/pi32v2-isa/blob/252f224d3f35598d65120ec32558a6cc2166785e/hw/fm1-2026-11-15-excprobe/README.md)
observed timer interrupts only outside the block. The stack switch
already masks interrupts, but `mmu_move` preserves this boundary even
when called with interrupts enabled. A batch publishes each tag before
clearing its source. Further batches use the remaining count returned
by REP. The report counts the whole routine as assembly. Tests check
the write gate, unaligned addresses, IRQ mask and sizes around 32 pages.
A stepped emulator test requests a timer interrupt between the two
stores and checks that both tags have moved before the handler runs.

The [interrupt port](../system/interrupt.c) decrements its nesting counter
in C. The outer unlock couples an unsigned branch with the PI32v2 STI.
When an interrupt is already pending, the timer saves the address of the
following return instruction at `0x0d82`. The empty boot trace finds its
RAM alias `0x02000d82` at offsets 298 through 301 of the `app_core` stack
buffer after a failed read of record 104. The [MMU test](../tests/diff/test_diff_memory.py)
steps through the timer entry and checks the saved PC, flags and caller
stack. The report counts the whole unlock routine as assembly.

## Task stacks and switching

[Task stacks](../system/stack.c) reserve virtual space in a 480-page arena.
Only the top page is initially backed. A switch retains the live frames
and transfers the unused pages below the outgoing stack pointer. Tests
compare the initial 19-word frame and switches between unequal stacks.
[Interrupt-driven task switches](../system/switch.S) need assembly to change
the active stack, save and restore all registers and issue RTI. C handles
page management, task selection and interrupt acknowledgement.

[Scheduler startup](../system/scheduler_boot.c) programs the tick timer
again before installing the switch interrupt. The boot stack remains
active until the MMU maps the first task. The port restores its 19-word
frame and uses RTI to enter the task without a C return. The match report
counts the whole mixed C and assembly entry as assembly. Tests verify
the initial register file, both return addresses and status. A successful
RTI never reaches the diagnostic reads of R4–R7, SP, USP, SSP and RETI.
The context test enters this halt path explicitly.

The [stack switch](../system/stack.c) checks the outgoing stack pointer,
the incoming pointer and then the outgoing guard. A differential test
lets the reset hook return after repairing each pointer and verifies that
the switch uses the repaired values to transfer spare pages. The incoming
task becomes visible before the software interrupt is cleared. The IRQ
has already saved the task registers on the user stack. During the page
transfers the switch holds the return address in a register, then hands
the new task back to the IRQ in `r0`. The [context test](../tests/diff/test_diff_context.py)
checks the interrupt stack pointer when the switch clears the request.
The [compiler flags](../reconstruction/compiler.mk) apply the naked
calling convention to this function after C lowering. The compiler
emits the final `rts` without a second prologue or a trap at `0x11ee`.
The placed function matches all 164 bytes. The layout check also covers
the two self-branches after the interrupt mask routines and the return
after `context_irq`'s RTI. These words sit outside the function symbols.

The BR23 RTOS also uses internal RAM for the IRQ queue send path,
the tick and list operations, and timeout accounting. Each group stays
in a single input section so the assembler can use local branches.
Both links check the RAM location of every member in
[the kernel tests](../tests/test_kernel.py).

The [switch test](../tests/switch_burst.py) raises SPI DMA, LE RX and tick
interrupts together during a software context switch. It checks all 19
saved words on the outgoing stack and the restored registers at each IRQ
entry. With these handlers the pending interrupts wait for RTI and run in
priority order before the incoming task's first instruction. IRQ entry
closes bit 8 of ICFG in the emulator. STI opens only bit 9. This exercises
pending lines during a handler, without forcing nested execution by
changing the processor's mask. The test checks the SPI and ATT replies,
the stack guards and the following scheduler switch.

At the end of the LE session the test changes one byte of the current
task's guard. The next real software interrupt enters `stack_fault` with
the task still active. Both images reach the same P33 reset write before
any page mapping changes or the software interrupt is cleared.

[Stack tracing](../tests/stack_trace.py) records SP at each firmware
instruction. Each task keeps its virtual reservation throughout the
measurement. The test subtracts the unmapped first page and the four-byte
guard from the lowest SP above its stack base. It checks space for another
19-word context. The interrupt stack has 2048 usable bytes between guards.
These are the lowest observed reserves in bytes on both images.

| Scenario | Task | Interrupt stack |
| --- | --- | --- |
| [Boot through LE and ACL traffic](../tests/diff/test_diff_hci_host.py) | 716 in app_core and sys_event, 1908 in btstack | 1484 |
| [Classic page completion IRQ](../tests/diff/test_diff_classic_irq.py) | No task running | 1404 |
| [XInput after USB configuration](../tests/diff/test_diff_input_loop.py) | 3552 in user_main, 816 in IDLE | 1860 |

At the scheduler write that clears each software interrupt, the monitor
compares the incoming owner, every saved stack pointer, the page table
and both levels of the physical page allocator. The transfer has finished
at this point. The monitor checks for duplicate physical pages and
overlapping virtual stacks. Only the running task maps its whole usable
stack. Other tasks retain the pages from their saved context to the top.

The monitor compares each mask ROM service, its arguments and SP, SSP and
USP on entry. Relocated task names in `strcmp` must match the linked
symbol and its full terminated string. The monitor discards calls after
comparison. The [ROM model](../tests/machine.py) cannot measure stack
space used inside the chip's ROM. These observations cover the scheduled
workloads above and do not establish a worst-case bound.

## Heap and fault handling

The allocator's initialization flag and three heap words occupy 16 bytes
immediately after the application registry. The reset copy covers them
before the BSS clear starts at `0x6a00`. The BR23 SDK places these objects
in `.mem_data`. The [kernel state](../system/kernel_state.c) keeps them in
one initialized section so a load from flash resets them even on a warm
start. The [layout tests](../tests/test_layout.py) require actual load bytes
and verify the word boundary after the byte flag.

The [heap](../system/heap.c) uses a page-based variant of `sbrk`. Its two
sentinels map the first and last pages of the virtual arena. A negative
increment returns pages to the pool after [coalescing](../system/heap_release.c).
The allocation marker is `0x5a5a0000`. A request with any of its bits set
fails before mapping payload pages, even when the virtual arena has room.
The first such size is 128 KiB. A zero-byte request
still reserves eight bytes in 3.6.0.5. The pinned SDK's `heap_mmu.c.o`
enters an assertion loop on that input, so the SDK build keeps the C
allocator too. [The heap tests](../tests/diff/test_diff_memory.py) also exercise all
six release orders for three neighbouring blocks, with the first split
leaving eight, four or zero bytes before a page boundary. A second trace
checks which pages remain mapped as four blocks merge in stages.

The [reset hooks](../system/fault.c) distinguish failures in the MMU, heap,
stack, buffer pool and wake pin controller. The [fault tests](../tests/diff/test_diff_memory.py) check which handler ran
and compare all P33 writes through the first reset request. They enter the
layout and stack guard hooks directly. Other cases exercise page exhaustion,
a duplicate mapping, inconsistent page ownership and stack exhaustion. The
remaining tests invalidate each of the four pool and allocation guards in
turn, then check the first invalid pin of each short GPIO port and unused
wake codes.

The [diagnostic formatter](../system/diagnostic.c) runs in both builds without
the system library. The serial output is disabled, but `vprintf` still
parses the format, consumes arguments and returns the number of characters.
The [tests](../tests/diff/test_diff_printf.py) check that precision consumes an argument
without truncating a string and that a long long advances the argument list
by two words even though only its low word is printed. All five functions
match the 766-byte diagnostic section. Empty HCI command formats share
the terminator of the formatter's `(null)` string.

## Task table and timers

The [task table](../system/task_config.c) gives stack sizes in words and
queue sizes in bytes. The task tests instantiate all nine configurations
in a fresh [heap](../system/heap.c), compare their stack and mailbox allocations
and remove them again. They use test entry points to isolate scheduling
from the nine task bodies. Missing task metadata and a failed spawn both
request a P33 reset. The [fault tests](../tests/diff/test_diff_memory.py) stop at the
first reset write and check which arguments reached the scheduler.
No SI caller consumes a status from the task launch wrapper. Its private
interface returns void. The emulator also checks the zero left in R0 on
each successful start. The [termination wrapper](../system/task_stop.c)
returns the SDK status, which its SI callers discard.
Mailbox tests exercise callback arguments,
results, semaphore notifications and cancellation. The ARM test follows
the Switch connect request through both SPI controllers to the real
`btmainstack` queue and checks the event consumed by the SI reader.

The [high resolution timer](../system/timer.c) runs callbacks every two
milliseconds or a multiple of that interval. Before walking the dynamic
queues, it checks the SDK [static timer registry](../reconstruction/data.ld).
The stock board has no static entries. The [BR23 macro](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/00efdd41b474a85c259bbab5ce1992e54df3a354/include_lib/system/timer.h#L9-L35)
`SYS_HI_TIMER_ADD` puts a 16-byte writable record in `.hi_timer`. Each
record holds a callback, its argument, a period in milliseconds and the
next deadline in Timer 1 ticks. With an initial deadline of zero, a 6 ms
timer runs on the first interrupt and every third active tick after that.
The [development test](../tests/image/test_development.py) checks both the interrupt
pending during a NOR write and the period after a restart.

The [user timer](../system/user_timer.c)
uses the same clock but leaves the sleep vote unchanged. A cancelled
high-priority timer still prevents sleep until the next dispatch.

The [timer task](../system/task_timer.c) posts callbacks to their owning
task on the 100 Hz time base. Both schedulers share two preallocated
records before falling back to the heap. The
tests follow messages through real queues. With a missing owner queue,
the timer task posts to `app_core` and retries on the next scan. Two
successful posts deliver a one-shot callback twice in this scenario.
The tests switch the current task to drain the queue and make no claim
about the scheduling of this case on hardware.

The task and high-priority handlers use the same [release operation](../system/timer_release.h).
The two schedulers share the BR23 system timer section, each with its own
release path. Both unlink under the interrupt
lock, return a static slot in the critical section and free a heap record
only after unlocking. The calls to the shared list and slot helpers
are short in the high-priority group and long in the more distant task
group. Tests check both paths, including removal of a queued callback
and reuse of a released slot. The [dispatch loop](../system/timer_dispatch.c)
and [public wrappers](../system/timer_api.c) keep the original branch widths.
Together the timer services occupy 1,754 contiguous bytes from
`0x1e2a538` through `0x1e2ac11`. This includes the Timer 1 setup code.
The [interrupt handler](../system/timer_clock.c) is separate.
