# Kernel and heap

[SI 3.6.0.5](../README.md)

The [kernel](../kernel/) follows the BR23 SDK's preemptive scheduler with
eight priorities, a 100 Hz tick and one mailbox per task.

## Tasks

Each application supplies a [task table](../kernel/task_config.h) ending
with a null name. The [kernel](../kernel/task_config.c) looks up each task
by name when it starts. The [minimal application](../tests/link/minimal/tasks.c)
needs only `systimer`, `app_core` and `sys_event` for startup.

The [gamepad table](../apps/gamepad/tasks.c) sets the priority, stack size
in 32-bit words and mailbox size in bytes. Higher priorities run first.

| Task | Priority | Stack | Mailbox | Work |
| --- | ---: | ---: | ---: | --- |
| `sys_event` | 7 | 256 | 0 | System events |
| `systimer` | 7 | 256 | 0 | Timers that run in tasks |
| `btctrler` | 5 | 512 | 512 | Bluetooth controller |
| `user_main` | 5 | 1024 | 768 | Input, reports, feedback and lights |
| `btmainstack` | 5 | 1280 | 768 | Bluetooth modes and connections |
| `dw_update` | 5 | 256 | 128 | Firmware update |
| `btstack` | 4 | 1024 | 768 | Bluetooth host |
| `usb_msd` | 3 | 1024 | 512 | USB mass storage |
| `app_core` | 1 | 512 | 128 | Board startup and applications |

An unknown name or a failed start resets the chip.

A [mailbox](../kernel/message.c) takes a whole message or reports that it is
full. Senders never wait. A message can also carry a callback, which the
receiving task runs.

The scheduler switches tasks in software interrupt 0. The interrupt
[saves 19 words](../kernel/switch.S) on the stack of the old task and returns
into the new one. `stack_switch` must stay `naked` (see the
[Makefile](../Makefile)): the interrupt has already saved the registers.

`interrupt_lock` nests. One unlock too many wraps the counter and leaves
interrupts off.

## Memory

The [MMU driver](../kernel/mmu.c) maps 128-byte pages. The table of 1,536
entries must be aligned to 16 KiB and sits at 0x2c000. 941 physical pages come
from the RAM on both sides of it, without the vectors and the last 128 bytes,
where the bootloader keeps its update state.

Each [task stack](../kernel/stack.c) reserves a range in an arena of 480 virtual
pages. The first page of the range is never mapped, and a guard word starts the
second. Only the running task has its whole stack mapped. The switch moves the
unused pages to the next task, so a sleeping task keeps only the pages with live
data.

The pages move in a PI32v2 REP block. No interrupt enters such a block
([measurements, group 12](https://github.com/jvitkauskas/pi32v2-isa/blob/252f224d3f35598d65120ec32558a6cc2166785e/hw/fm1-2026-11-15-excprobe/README.md)),
so a handler never sees a page in two places.

These are the smallest stack reserves seen in the
[emulator](../tests/stack_trace.py), in bytes. They are not a worst case, and do
not include the stack that the mask ROM uses.

| Scenario | Task | Interrupt stack |
| --- | --- | ---: |
| [Boot, LE and ACL traffic](../tests/diff/test_diff_hci_host.py) | 716 in `app_core` and `sys_event`, 1908 in `btstack` | 1484 |
| [Classic page completion](../tests/diff/test_diff_classic_irq.py) | None running | 1404 |
| [XInput after USB configuration](../tests/diff/test_diff_input_loop.py) | 3552 in `user_main`, 816 in idle | 1860 |

The [heap](../kernel/heap.c) maps pages as it grows and returns them when free
blocks merge. The factory marks blocks with `0x5a5a0000`, so a request with any
of these bits set fails. The first such size is 128 KiB. A request for zero
bytes takes eight.

Each kind of [failure](../kernel/fault.c), such as a damaged guard or no free
page, has a handler of its own. All of them ask the PMU for a reset.

## Timers

The [high resolution timer](../kernel/timer.c) runs callbacks in the Timer 1
interrupt, every 2 ms or a multiple. A timer of its high queue keeps the board
awake, and a cancelled one still does until the next interrupt.
`SYS_HI_TIMER_ADD` adds a static timer. The stock board has none, but the
[development image](building.md#room-for-new-code) does.

The [timer task](../kernel/task_timer.c) counts 100 Hz ticks and posts callbacks
to the task that made the timer. If the mailbox of the owner is gone, it posts
to `app_core` and leaves the timer due, so a one-shot callback can run twice.
The factory does the same.

## Idle

The [idle task](../kernel/idle.c) feeds the watchdog and frees deleted tasks. If
the next deadline is at least two ticks away and no client objects, it
[sleeps](power.md#sleep). Afterwards the tick counter advances by the time that
has passed. Two limits come from the factory: the product of clock rate and
duration wraps at 32 bits, and an indefinite sleep repeats the last correction.
