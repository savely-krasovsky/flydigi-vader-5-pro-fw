#include "cpu/br23/setup.h"
#include "cpu/br23/clock_boot.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/crc.h"
#include "cpu/br23/debug.h"
#include "kernel/kernel.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"
#include "kernel/timer_clock.h"
#include <string.h>

uint32_t __irq_stack_guard[4] __attribute__((used, section(".stack_magic")));
uint32_t __irq_stack_upper_guard[4] __attribute__((used, section(".stack_magic0")));

/* The code of the timeout for P3_WDT_CON. */
enum { WDT_4S = 12, GUARD_FILL = 0x5a };

void setup_arch(void)
{
    memory_init();
    memset(__irq_stack_guard, GUARD_FILL, sizeof __irq_stack_guard);
    memset(__irq_stack_upper_guard, GUARD_FILL, sizeof __irq_stack_upper_guard);
    wdt_init(WDT_4S);
    clock_enable_scaling();
    clock_start();
    clock_dump();
    reset_source_dump();
    power_reset_source_dump();
    request_irq(IRQ_EXCEPTION, 2, exception_irq_handler, 0);
    debug_init();
    sys_timer_init();
    tick_timer_init();
    crc_start();
}
