#include "driver/sleep_timer.h"
#include "driver/br23.h"
#include "system/interrupt.h"
#include "system/sleep.h"
#include "driver/p33.h"
#include "driver/power.h"

enum { SECOND_US = 1000000 };

bool sleep_timer_active(unsigned index)
{
    return (p33_read(P3_PMU_CON5) & (index ? TIMER_SYSTEM : TIMER_CLIENTS)) != 0;
}

uint32_t sleep_timer_remaining(void)
{
    uint32_t elapsed = p33_read_counter(TIMER_CLIENTS);
    return p33_read_period(P3_LP_PRD00) - elapsed;
}

bool sleep_timer_set(uint8_t address, uint32_t usec)
{
    uint32_t period = (uint64_t)power.frequency * usec / SECOND_US;
    if (period < power.minimum)
        return false;

    /* Start clock recovery before the deadline. The three stabilization
     * delays are encoded as exponents in the board power configuration. */
    uint32_t wake = period - power.overhead;
    for (unsigned i = 0; i < sizeof power.stabilization; i++)
        wake -= 1u << power.stabilization[i];
    p33_program_timer(address, wake, period);
    return true;
}

uint32_t sleep_timer_usec(uint32_t cycles)
{
    return (uint64_t)cycles * SECOND_US / power.frequency;
}

uint32_t sleep_timer_period(uint8_t address)
{
    return sleep_timer_usec(p33_read_period(address));
}

uint32_t sleep_timer_elapsed(uint8_t select)
{
    return sleep_timer_usec(p33_read_counter(select));
}

uint64_t sleep_timer_cycles(uint32_t usec)
{
    uint64_t product = (uint64_t)power.frequency * usec;
    return product / SECOND_US + (product % SECOND_US != 0);
}

enum {
    ACK_WAKE = 1u << 4,
    WAKE_PENDING = 1u << 5,
    ACK_PERIOD = 1u << 6,
    PERIOD_PENDING = 1u << 7,
    SYSTEM_SLEEP = 1u << 2,
    MARGIN_US = 1500
};

static void wake_clients(void)
{
    p33_or(P3_LP_TMR0_CON, ACK_WAKE);
    uint8_t setting = p33_read(P3_ANA_CON9);
    p33_update(P3_ANA_CON9, 0, 4, 12);
    power_resume_clients(power.client_duration);
    p33_update(P3_ANA_CON9, 0, 4, setting & 15);
}

static INTERRUPT void sleep_clients_irq(void)
{
    uint8_t status = p33_read(P3_LP_TMR0_CON);
    if (status & PERIOD_PENDING)
        p33_or(P3_LP_TMR0_CON, ACK_PERIOD);
    if (status & WAKE_PENDING)
        wake_clients();
}

static INTERRUPT void sleep_system_irq(void)
{
    uint8_t status = p33_read(P3_LP_TMR1_CON);
    if (status & PERIOD_PENDING)
        p33_or(P3_LP_TMR1_CON, ACK_PERIOD);
    if (status & WAKE_PENDING)
        p33_or(P3_LP_TMR1_CON, ACK_WAKE);
}

void sleep_timer_start(void)
{
    power.clients.next = power.clients.previous = &power.clients;
    p33_write(P3_LP_TMR0_CON, ACK_PERIOD | ACK_WAKE);
    p33_write(P3_LP_TMR0_CON, ACK_PERIOD | 0x0d);
    interrupt_register(IRQ_LP_TIMER0, 3, sleep_clients_irq);
    PMU_CONTROL |= 1u << 2;

    power.system.next = power.system.previous = &power.system;
    p33_write(P3_LP_TMR1_CON, ACK_PERIOD | ACK_WAKE);
    p33_write(P3_LP_TMR1_CON, ACK_PERIOD | ACK_WAKE | 0x0d);
    interrupt_register(IRQ_LP_TIMER1, 3, sleep_system_irq);
    PMU_CONTROL |= 1u << 3;
    if (power.flags & SYSTEM_SLEEP)
        sleep_register();
}

void sleep_timer_rearm(void)
{
    if (!sleep_timer_active(0))
        return;

    uint32_t remaining = sleep_timer_remaining();
    uint32_t elapsed = sleep_timer_elapsed(TIMER_CLIENTS);
    uint32_t margin = power.overhead_us + MARGIN_US;
    if (margin < sleep_timer_usec(remaining)) {
        uint32_t period = sleep_timer_cycles(elapsed + margin);
        p33_program_timer(P3_LP_RSC00, period - power.overhead, period);
        p33_write(P3_PMU_CON4, 1u << 5);
        power.client_duration = sleep_timer_period(P3_LP_PRD00);
    }
    for (;;) {
        uint8_t status = p33_read(P3_LP_TMR0_CON);
        if (status & PERIOD_PENDING)
            break;
        if (status & WAKE_PENDING)
            wake_clients();
    }
    p33_or(P3_LP_TMR0_CON, ACK_PERIOD);
}
