#include "cpu/br23/setup.h"
#include "driver/br23.h"
#include "cpu/br23/clock_boot.h"
#include "driver/crc.h"
#include "cpu/br23/debug.h"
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
    /* The PMU reset path sets bit 6 before reading the cause. Its
     * other effects are unknown. Keep the low-power clock bits intact. */
    if (p33_read(P3_PMU_CON1) & (1u << 7)) {
        p33_or(P3_PMU_CON1, 1u << 6);
        p33_read(P3_RST_SRC);
    }
}

/* The code of the timeout for P3_WDT_CON. */
enum { WDT_4S = 12 };

void setup_arch(void)
{
    debug_stack_init();
    p33_and(P3_WDT_CON, (uint8_t)~WATCHDOG_ENABLE);
    watchdog_set(0);
    watchdog_set(WDT_4S);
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
