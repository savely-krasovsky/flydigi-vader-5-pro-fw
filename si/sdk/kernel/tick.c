#include "kernel/tick.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/power.h"
#include "kernel/idle.h"
#include "kernel/interrupt.h"
#include "kernel/scheduler.h"
#include "system/generic/jiffies.h"

/* The run-time counter starts with the tasks. Board jiffies start at ten. */
static volatile uint32_t os_ticks;

void vMainConfigureTimerForRunTimeStats(void)
{
    os_ticks = 0;
}

INTERRUPT void tick_irq(void)
{
    jiffies++;
    TICK_CON |= TICK_CLEAR;
    os_ticks++;
    if (xTaskIncrementTick())
        vPortYield();
}

void tick_stop(void)
{
    TICK_CON = 0;
}

void tick_restart(void)
{
    TICK_CNT = 0;
    TICK_PRD = clk_get("sys") / TICKS_PER_SECOND;
    TICK_CON = TICK_ENABLE;
}

CLOCK_CRITICAL_HANDLE_REG(tick, tick_stop, tick_restart);

MODULE_STATE volatile uint32_t sleep_cycles = 0;
MODULE_STATE uint32_t paused_count = 0;
MODULE_STATE volatile uint8_t tick_paused = 0;

void tick_pause(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    tick_paused = 1;
    paused_count = TICK_CNT;
    TICK_CON = TICK_CLEAR;
}

void tick_resume(void *context, uint32_t usec)
{
    (void)context;
    if (usec != POWER_FOREVER) {
        uint32_t elapsed = usec / TICK_US;
        vTaskStepTick(elapsed);
        jiffies += elapsed;
        /* The first value is lost. The product wraps at 32 bits before the
         * division. */
        sleep_cycles = usec % TICK_US;
        sleep_cycles = clk_get("sys") * usec / SECOND_US;
    }
    uint32_t period = clk_get("sys") / TICKS_PER_SECOND - 1;
    uint32_t count = paused_count + sleep_cycles;
    if (count <= period)
        TICK_CNT = count;
    TICK_PRD = period;
    TICK_CON = TICK_CLEAR | TICK_ENABLE;
    tick_paused = 0;
}

bool tick_is_paused(void)
{
    return tick_paused;
}

uint32_t uptime_ticks(void)
{
    return jiffies;
}

void tick_start(void)
{
    request_irq(IRQ_TICK_TMR_IDX, 1, tick_irq, 0);
    int rate = clk_get("sys");
    TICK_CNT = 0;
    TICK_PRD = rate / TICKS_PER_SECOND - 1;
    TICK_CON = TICK_CLEAR | TICK_ENABLE;
}

void tick_timer_init(void)
{
    tick_start();
}
