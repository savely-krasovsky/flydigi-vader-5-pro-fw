#include "driver/wake_timer.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/p33_bus.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/sleep_timer.h"
#include "kernel/interrupt.h"
#include "kernel/sleep.h"
#include "include_lib/driver/cpu/br23/asm/power_interface.h"

enum { SECOND_US = 1000000 };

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

void power_suspend(ListHead *head, uint32_t usec)
{
    /* Every client gets to prepare before any clocks are suspended. */
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (client->ops && client->ops->suspend_probe)
            client->ops->suspend_probe(client->context);
    }
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (client->ops && client->ops->suspend_post)
            client->ops->suspend_post(client->context, usec);
    }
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

/* Time for the clients to resume before the next wake. */
enum { MARGIN_US = 1500 };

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
        if (client->ops && client->ops->resume_post)
            client->ops->resume_post(client->context, usec);
    }
}

/* The core supply stays at 1.2 V until the last callback returns. */
static void wake_clients(void)
{
    p33_or(P3_LP_TMR0_CON, LP_TIMER_ACK_WAKE);
    uint8_t setting = p33_read(P3_ANA_CON9);
    p33_update(P3_ANA_CON9, P33_FIELD(SYSVDD_LEVEL), SYSVDD_1200_MV);
    power_resume_clients(power.client_duration);
    p33_update(P3_ANA_CON9, P33_FIELD(SYSVDD_LEVEL), setting & SYSVDD_LEVEL);
}

static INTERRUPT void sleep_clients_irq(void)
{
    uint8_t status = p33_read(P3_LP_TMR0_CON);
    if (status & LP_TIMER_PERIOD)
        p33_or(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD);
    if (status & LP_TIMER_WAKE)
        wake_clients();
}

static INTERRUPT void sleep_system_irq(void)
{
    uint8_t status = p33_read(P3_LP_TMR1_CON);
    if (status & LP_TIMER_PERIOD)
        p33_or(P3_LP_TMR1_CON, LP_TIMER_ACK_PERIOD);
    if (status & LP_TIMER_WAKE)
        p33_or(P3_LP_TMR1_CON, LP_TIMER_ACK_WAKE);
}

void sleep_timer_start(void)
{
    power.clients.next = &power.clients;
    power.clients.previous = &power.clients;
    p33_write(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD | LP_TIMER_ACK_WAKE);
    p33_write(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD | LP_TIMER_INTERRUPTS | LP_TIMER_ENABLE);
    interrupt_register(IRQ_LP_TIMER0, 3, sleep_clients_irq);
    PMU_CONTROL |= PMU_CLIENT_TIMER_IRQ;

    power.system.next = &power.system;
    power.system.previous = &power.system;
    p33_write(P3_LP_TMR1_CON, LP_TIMER_ACK_PERIOD | LP_TIMER_ACK_WAKE);
    p33_write(P3_LP_TMR1_CON,
              LP_TIMER_ACK_PERIOD | LP_TIMER_ACK_WAKE | LP_TIMER_INTERRUPTS | LP_TIMER_ENABLE);
    interrupt_register(IRQ_LP_TIMER1, 3, sleep_system_irq);
    PMU_CONTROL |= PMU_SYSTEM_TIMER_IRQ;
    if (power.flags & SYSTEM_SLEEP)
        sleep_register();
}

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
        p33_write(P3_PMU_CON4, TIMER_CLIENTS_START);
        power.client_duration = sleep_timer_period(P3_LP_PRD00);
    }
    for (;;) {
        uint8_t status = p33_read(P3_LP_TMR0_CON);
        /* A completed period wins even when both flags arrive together.
         * Leave the wake indication for the client interrupt. */
        if (status & LP_TIMER_PERIOD) {
            p33_or(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD);
            break;
        }
        if (status & LP_TIMER_WAKE)
            wake_clients();
    }
}
