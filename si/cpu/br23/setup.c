#include "cpu/br23/setup.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/clock_boot.h"
#include "driver/crc.h"
#include "driver/debug.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "kernel/init.h"
#include "kernel/tick.h"
#include "kernel/timer_clock.h"

static int radio_defaults(void)
{
    radio_set_default_caps();
    return 0;
}

early_initcall(radio_defaults);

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

void setup_arch(void)
{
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
}
