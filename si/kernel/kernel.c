#include "kernel/kernel.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/clock_boot.h"
#include "driver/crc.h"
#include "driver/debug.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "kernel/idle.h"
#include "kernel/interrupt.h"
#include "kernel/kernel_state.h"
#include "kernel/mailbox.h"
#include "kernel/mmu.h"
#include "kernel/stack.h"
#include "kernel/task_config.h"
#include "kernel/tick.h"
#include "kernel/timer_list.h"
#include <string.h>

static void init_stack_arena(void)
{
    stacks.begin = VIRTUAL_BASE;
    stacks.end = stacks.begin + STACK_PAGES * PAGE_SIZE;
    stacks.bytes = stacks.end - stacks.begin;
    stacks.first = 0;
    stacks.capacity = stacks.limit = STACK_PAGES;
    stacks.used = 0;
    memset(stacks.slots, 0, sizeof stacks.slots);
    for (unsigned i = stacks.first; i < stacks.limit; i++)
        stacks.available[i / PAGES_PER_WORD] |= 1u << (i % PAGES_PER_WORD);
}

static void check_reset(void)
{
    (void)RESET_SOURCE;
    if (p33_read(P3_PMU_CON1) & 0x80) {
        p33_or(P3_PMU_CON1, 0x40);
        p33_read(P3_RST_SRC);
    }
}

/* The code of the timeout for P3_WDT_CON. */
enum { WATCHDOG_TIMEOUT = 12 };

_Noreturn void kernel_start(void)
{
    mailbox_init();
    if (!memory_ready) {
        memory_ready = true;
        mmu_init();
        init_stack_arena();
    }

    debug_stack_init();
    p33_and(P3_WDT_CON, (uint8_t)~WATCHDOG_ENABLE);
    watchdog_set(0);
    watchdog_set(WATCHDOG_TIMEOUT);
    watchdog_command(WATCHDOG_ENABLE);
    clock_enable_scaling();
    clock_start();
    clock_read_status();
    check_reset();
    debug_start();
    timer_clock_start();
    tick_timer_init();
    crc_start();
    task_launch(app_core, core_name);
    scheduler_start();

    /* scheduler_start() returns only if it cannot create the idle task. */
    interrupt_unlock();
    for (;;)
        __asm__ volatile("idle" ::: "memory");
}
