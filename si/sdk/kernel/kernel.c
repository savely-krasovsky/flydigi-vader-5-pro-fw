#include "kernel/kernel.h"
#include "cpu/br23/setup.h"
#include "kernel/idle.h"
#include "kernel/interrupt.h"
#include "kernel/kernel_state.h"
#include "kernel/mailbox.h"
#include "kernel/mmu.h"
#include "kernel/stack.h"
#include "kernel/task_config.h"
#include "system/task.h"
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

void memory_init(void)
{
    if (!memory_ready) {
        memory_ready = true;
        mmu_init();
        init_stack_arena();
    }
}

_Noreturn void kernel_start(void)
{
    mailbox_init();
    setup_arch();
    task_create(app_core, NULL, core_name);
    scheduler_start();

    /* scheduler_start() returns only if it cannot create the idle task. */
    local_irq_enable();
    for (;;)
        __asm__ volatile("idle" ::: "memory");
}
