#include "kernel/kernel.h"
#include "cpu/br23/setup.h"
#include "kernel/idle.h"
#include "kernel/interrupt.h"
#include "kernel/mailbox.h"
#include "kernel/task_config.h"
#include "system/task.h"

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
