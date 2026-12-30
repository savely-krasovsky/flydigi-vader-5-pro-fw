#include "driver/wake_timer.h"
#include "driver/br23.h"
#include "cpu/br23/p33_bus.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/sleep_timer.h"
#include "kernel/interrupt.h"
#include "kernel/sleep.h"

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

/* Time for the clients to resume before the next wake. */
enum { MARGIN_US = 1500 };

/* The core supply stays at 1.2 V until the last callback returns. */
static void wake_clients(void)
{
    p33_or_1byte(P3_LP_TMR0_CON, LP_TIMER_ACK_WAKE);
    uint8_t setting = GET_SYSVDD_VOL_SEL();
    SYSVDD_VOL_SEL(SYSVDD_VOL_SEL_120V);
    __low_power_resume(low_power_hdl.client_duration);
    SYSVDD_VOL_SEL(setting);
}

static INTERRUPT void sleep_clients_irq(void)
{
    uint8_t status = p33_rx_1byte(P3_LP_TMR0_CON);
    if (status & LP_TIMER_PERIOD)
        p33_or_1byte(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD);
    if (status & LP_TIMER_WAKE)
        wake_clients();
}

static INTERRUPT void sleep_system_irq(void)
{
    uint8_t status = p33_rx_1byte(P3_LP_TMR1_CON);
    if (status & LP_TIMER_PERIOD)
        p33_or_1byte(P3_LP_TMR1_CON, LP_TIMER_ACK_PERIOD);
    if (status & LP_TIMER_WAKE)
        p33_or_1byte(P3_LP_TMR1_CON, LP_TIMER_ACK_WAKE);
}

void sleep_timer_start(void)
{
    low_power_hdl.clients.next = &low_power_hdl.clients;
    low_power_hdl.clients.previous = &low_power_hdl.clients;
    p33_tx_1byte(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD | LP_TIMER_ACK_WAKE);
    p33_tx_1byte(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD | LP_TIMER_INTERRUPTS | LP_TIMER_ENABLE);
    request_irq(IRQ_LP_TIMER0_IDX, 3, sleep_clients_irq, 0);
    JL_P33->PMU_CON |= PMU_CLIENT_TIMER_IRQ;

    low_power_hdl.system.next = &low_power_hdl.system;
    low_power_hdl.system.previous = &low_power_hdl.system;
    p33_tx_1byte(P3_LP_TMR1_CON, LP_TIMER_ACK_PERIOD | LP_TIMER_ACK_WAKE);
    p33_tx_1byte(P3_LP_TMR1_CON,
                 LP_TIMER_ACK_PERIOD | LP_TIMER_ACK_WAKE | LP_TIMER_INTERRUPTS | LP_TIMER_ENABLE);
    request_irq(IRQ_LP_TIMER1_IDX, 3, sleep_system_irq, 0);
    JL_P33->PMU_CON |= PMU_SYSTEM_TIMER_IRQ;
    if (low_power_hdl.flags & SLEEP_EN)
        sleep_register();
}

void sleep_timer_rearm(void)
{
    if (!__hw_nv_timer_is_runnig(0))
        return;

    uint32_t remaining = sleep_timer_remaining();
    uint32_t elapsed = __hw_nv_timer_get_pass_time(TIMER_CLIENTS);
    uint32_t overhead = low_power_hdl.overhead_us;
    uint32_t margin = overhead + MARGIN_US;
    if (margin < __tus_cnt(remaining)) {
        uint32_t period = __tcnt_us(elapsed + overhead + MARGIN_US);
        p33_write_begin(P3_LP_RSC00);
        P33_WRITE_WORD(period - low_power_hdl.overhead);
        P33_WRITE_WORD(period);
        p33_cs_l;
        p33_tx_1byte(P3_PMU_CON4, TIMER_CLIENTS_START);
        low_power_hdl.client_duration = __hw_nv_timer_get_period(P3_LP_PRD00);
    }
    for (;;) {
        uint8_t status = p33_rx_1byte(P3_LP_TMR0_CON);
        /* A completed period wins even when both flags arrive together.
         * Leave the wake indication for the client interrupt. */
        if (status & LP_TIMER_PERIOD) {
            p33_or_1byte(P3_LP_TMR0_CON, LP_TIMER_ACK_PERIOD);
            break;
        }
        if (status & LP_TIMER_WAKE)
            wake_clients();
    }
}
