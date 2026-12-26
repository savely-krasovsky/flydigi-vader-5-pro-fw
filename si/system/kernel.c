#include "system/kernel.h"
#include "driver/adc.h"
#include "driver/regulator.h"
#include "storage/user_config.h"
#include "system/application.h"
#include "system/device.h"
#include "system/startup.h"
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
#include "system/mailbox.h"
#include "system/stack.h"
#include "system/task_config.h"
#include "system/tick.h"
#include "system/timer_clock.h"

static bool memory_ready;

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
        stack_init();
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
    tick_start();
    crc_start();
    task_launch(app_core, core_name);
    scheduler_start();

    /* The first RTI normally transfers control to the timer task. */
    interrupt_unlock();
    for (;;)
        __asm__ volatile("idle" ::: "memory");
}

void app_core(void)
{
    board_init();
    adc_start();
    user_config_load();
    devices_start();
    regulator_select(POWER_LDO15);
    application_start();

    /* The SDK application task allocates a 32-word receive buffer.
     * The message dispatcher consumes the typed prefix. */
    union {
        uint32_t words[32];
        Message message;
    } inbox;
    for (;;)
        if (task_wait(&inbox.message) == MESSAGE_RECEIVED)
            application_message(&inbox.message);
}
