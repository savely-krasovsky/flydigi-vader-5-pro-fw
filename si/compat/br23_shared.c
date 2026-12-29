/* Services shared by the Soundbox ADC, charger and wakeup drivers. */
#include "jieli_types.h"
#include <stdbool.h>
#include <asm/hwi.h>
#include <timer.h>
#undef SYS_HI_TIMER_ADD
#include "driver/p33.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"
#include <asm/power/p33.h>

extern void adc_idle(void *arg);

/* The BR23 has only CPU 0. */
void request_irq(u8 line, u8 priority, InterruptHandler handler, u8 cpu)
{
    if (cpu)
        cpu_assert_debug();
    interrupt_register(line, priority, handler);
}

void P33_CON_SET(u16 address, u8 shift, u8 width, u8 value)
{
    p33_update(address, shift, width, value);
}

u16 usr_timer_add(void *arg, TimerCallback callback, u32 ms, u8 priority)
{
    if (arg || ms != HIGH_TICK_MS || !callback)
        cpu_assert_debug();
    if (priority == 1 && callback != adc_idle)
        return timer_high_poll(callback);
    if (priority || callback != adc_idle)
        cpu_assert_debug();
    /* ADC leaves this user tick registered and ignores its ID. */
    timer_user_start();
    return 0;
}
