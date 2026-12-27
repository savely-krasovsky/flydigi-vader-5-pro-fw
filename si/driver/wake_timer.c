#include "driver/sleep_timer.h"
#include "driver/p33_bus.h"
#include "driver/br23.h"
#include "system/interrupt.h"
#include "system/sleep.h"
#include "driver/p33.h"
#include "driver/power.h"

enum { SECOND_US = 1000000 };

#pragma code_seg(".text.power.interval")
uint32_t sleep_timer_elapsed(uint8_t select)
{
    uint32_t elapsed;
    P33_BEGIN(P3_LP_CNTRD0, P33_SET);
    p33_transfer(select);
    p33_transfer(0);
    P33_READ_WORD(elapsed);
    P33_END();
    return sleep_timer_usec(elapsed);
}

void power_resume(uint32_t usec)
{
    power.suspended = 0;
    ListHead *link = power.system.next;
    while (link != &power.system) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops)
            client->ops->resume(client->context, usec);
    }
}

uint32_t sleep_timer_cycles(uint32_t usec)
{
    uint64_t product = (uint64_t)power.frequency * usec;
    return product / SECOND_US + (product % SECOND_US != 0);
}

#pragma code_seg()

enum {
    ACK_WAKE = 1u << 4,
    WAKE_PENDING = 1u << 5,
    ACK_PERIOD = 1u << 6,
    PERIOD_PENDING = 1u << 7,
    SYSTEM_SLEEP = 1u << 2,
    MARGIN_US = 1500
};

/* This sequence runs under either the timer interrupt or the polling
 * loop. Keep the analog override in effect through the final callback. */
#define WAKE_CLIENTS()                                                                             \
    do {                                                                                           \
        p33_or(P3_LP_TMR0_CON, ACK_WAKE);                                                          \
        uint8_t setting = p33_read(P3_ANA_CON9);                                                   \
        p33_update(P3_ANA_CON9, 0, 4, 12);                                                         \
        power_resume_clients(power.client_duration);                                               \
        p33_update(P3_ANA_CON9, 0, 4, setting & 15);                                               \
    } while (0)

/* The client interrupt has a short call to its two-phase resume walk. */
#pragma code_seg(".text.power.resume")
void power_resume_clients(uint32_t usec)
{
    power.suspended = 0;
    /* Clients can remove themselves in a callback. Resume all of them
     * before running any of the second-stage callbacks. */
    ListHead *link = power.clients.next;
    while (link != &power.clients) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops && client->ops->resume)
            client->ops->resume(client->context, usec);
    }
    link = power.clients.next;
    while (link != &power.clients) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops && client->ops->finish)
            client->ops->finish(client->context, usec);
    }
}

static INTERRUPT void sleep_clients_irq(void)
{
    uint8_t status = p33_read(P3_LP_TMR0_CON);
    if (status & PERIOD_PENDING)
        p33_or(P3_LP_TMR0_CON, ACK_PERIOD);
    if (status & WAKE_PENDING)
        WAKE_CLIENTS();
}
#pragma code_seg()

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
    power.clients.next = &power.clients;
    power.clients.previous = &power.clients;
    p33_write(P3_LP_TMR0_CON, ACK_PERIOD | ACK_WAKE);
    p33_write(P3_LP_TMR0_CON, ACK_PERIOD | 0x0d);
    interrupt_register(IRQ_LP_TIMER0, 3, sleep_clients_irq);
    PMU_CONTROL |= 1u << 2;

    power.system.next = &power.system;
    power.system.previous = &power.system;
    p33_write(P3_LP_TMR1_CON, ACK_PERIOD | ACK_WAKE);
    p33_write(P3_LP_TMR1_CON, ACK_PERIOD | ACK_WAKE | 0x0d);
    interrupt_register(IRQ_LP_TIMER1, 3, sleep_system_irq);
    PMU_CONTROL |= 1u << 3;
    if (power.flags & SYSTEM_SLEEP)
        sleep_register();
}

#pragma code_seg(".text.power.interval")
void sleep_timer_rearm(void)
{
    if (!sleep_timer_active(0))
        return;

    uint32_t remaining = sleep_timer_remaining();
    uint32_t elapsed = sleep_timer_elapsed(TIMER_CLIENTS);
    uint32_t overhead = power.overhead_us;
    uint32_t margin = overhead + MARGIN_US;
    if (margin < sleep_timer_usec(remaining)) {
        uint32_t period = sleep_timer_cycles(elapsed + overhead + MARGIN_US);
        P33_BEGIN(P3_LP_RSC00, P33_WRITE);
        P33_WRITE_WORD(period - power.overhead);
        P33_WRITE_WORD(period);
        P33_END();
        p33_write(P3_PMU_CON4, 1u << 5);
        power.client_duration = sleep_timer_period(P3_LP_PRD00);
    }
    for (;;) {
        uint8_t status = p33_read(P3_LP_TMR0_CON);
        /* A completed period wins even when both flags arrive together.
         * Leave the wake indication for the client interrupt. */
        if (status & PERIOD_PENDING) {
            p33_or(P3_LP_TMR0_CON, ACK_PERIOD);
            break;
        }
        if (status & WAKE_PENDING)
            WAKE_CLIENTS();
    }
}
