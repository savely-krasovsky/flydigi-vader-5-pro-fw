#include "system/kernel.h"
#include "reconstruction/catalog.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/clock_plan.h"
#include "driver/crc.h"
#include "driver/debug.h"
#include "driver/mmu.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "system/idle.h"
#include "system/interrupt.h"
#include "system/kernel_state.h"
#include "system/mailbox.h"
#include "system/stack.h"
#include "system/task_config.h"
#include "system/tick.h"
#include "system/timer_clock.h"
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

_Noreturn void kernel_start(void)
{
    mailbox_init();
    if (!memory_ready) {
        memory_ready = true;
        mmu_init();
        init_stack_arena();
    }

    debug_stack_init();
    p33_and(P3_WDT_CON, 0xef);
    watchdog_set(0);
    watchdog_set(12);
    watchdog_command(0x10);
    clock_enable_scaling();
    clock_start();
    clock_read_status();
    check_reset();
    debug_start();
    timer_clock_start();
    tick_timer_init();
    crc_start();
    task_launch(app_core, catalog.core_name);
    scheduler_start();

    /* The first RTI normally transfers control to the timer task. */
    interrupt_unlock();
    for (;;)
        __asm__ volatile("idle" ::: "memory");
}
