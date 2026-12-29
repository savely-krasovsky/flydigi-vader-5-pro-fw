#include "sdk/btctrler/le_event_irq.h"
#include "sdk/btctrler/le_timing.h"
#include "sdk/btctrler/radio_sleep.h"
#include "driver/br23.h"
#include "driver/power.h"

/* LeRadio.rx_valid: a successful reception, and above it the number of
 * events in a row without a packet. */
enum { VALID = 1, MISSED = 2, MISSED_LIMIT = 8 };

static void complete_event(LeSlot *slot)
{
    /* An instant that is further ahead than this has passed. */
    enum { LAST_FUTURE_EVENT = 0x7ffe };
    struct LeExtended *extended = slot->extended;
    LeRadio *radio = slot->radio;
    if (extended || !radio)
        return;
    if (radio->consecutive)
        --radio->consecutive;
    switch (radio->state) {
        case LE_ADVERTISING: {
            le_anchor_write(slot, ANCHOR_EVENT, UINT16_MAX);
            unsigned bank = radio->frame.tx_toggle & 1;
            le_prepare_tx(slot, radio->tx[0], bank);
            le_prepare_tx(slot, radio->tx[1], bank ^ 1);
            break;
        }
        case LE_CENTRAL:
        case LE_PERIPHERAL:
            if (radio->instant_valid) {
                uint16_t event = radio->frame.event_count;
                if ((uint16_t)(radio->instant - event - 1) >= LAST_FUTURE_EVENT) {
                    radio->instant_valid = 0;
                    radio->instant = 0;
                    le_set_priority(radio, LE_PRIORITY_CONNECTED);
                }
            }
            if (radio->callbacks && radio->callbacks->event)
                radio->callbacks->event(radio->context, radio->frame.event_count);
            break;
        default:
            break;
    }
}

/* The priority of the next event of a connection, or 0 to leave it. An idle
 * link steps down event by event and then starts again from the top. */
static uint8_t connection_priority(const LeRadio *radio, uint8_t status, uint8_t previous)
{
    if (radio->control.next != &radio->control || status >= MISSED_LIMIT)
        return LE_PRIORITY_HIGH;
    if (radio_all_sleeping())
        return LE_PRIORITY_LOW;
    if (radio->data.next != &radio->data)
        return LE_PRIORITY_HIGH;
    uint8_t priority = previous & LE_PRIORITY_LEVEL;
    if (priority == LE_PRIORITY_HIGH && ((previous & LE_PRIORITY_HELD) || !(status & VALID)))
        return 0;
    if (priority <= LE_PRIORITY_LOW)
        return LE_PRIORITY_HIGH;
    return priority < LE_PRIORITY_ADVERTISING ? LE_PRIORITY_LOW : priority - 1;
}

static void set_next_priority(LeRadio *radio)
{
    unsigned state = radio->state;
    uint8_t previous = radio->priority;
    radio->priority &= LE_PRIORITY_HELD | LE_PRIORITY_LEVEL;
    switch (state) {
        case LE_ADVERTISING:
            le_set_priority(radio, LE_PRIORITY_ADVERTISING);
            return;
        case LE_CENTRAL:
        case LE_PERIPHERAL:
            break;
        default:
            return;
    }

    uint8_t status = radio->rx_valid;
    if (!(status & VALID))
        status += MISSED;
    else
        status &= VALID;
    radio->rx_valid = status;
    if (radio->latency && !radio->latency_state) {
        if (status >= MISSED)
            le_set_priority(radio, LE_PRIORITY_HIGH);
        return;
    }
    uint8_t priority = connection_priority(radio, status, previous);
    if (priority)
        le_set_priority(radio, priority);
}

static void apply_latency(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    if ((radio->state != LE_CENTRAL && radio->state != LE_PERIPHERAL) || !radio->latency)
        return;
    if (radio->tx[0] || radio->tx[1] || !(radio->rx_valid & VALID))
        le_hold(radio, 1);
    if (radio->hold) {
        --radio->hold;
        le_latency_disable(slot);
    } else {
        slot->radio->latency_state = LE_LATENCY_ALLOWED;
        le_anchor_write(slot, ANCHOR_MODE,
                        (uint16_t)le_anchor_read(slot, ANCHOR_MODE) | ANCHOR_USE_LATENCY);
        le_anchor_write(slot, ANCHOR_LATENCY,
                        (uint16_t)le_anchor_read(slot, ANCHOR_LATENCY) | ANCHOR_LATCH_LATENCY);
    }
}

/* Both slots share this. */
static unsigned extra_window;

static void track_window(LeSlot *slot)
{
    enum { STEP_US = 100, LIMIT_US = 2000 };
    LeRadio *radio = slot->radio;
    if (radio->rx_valid & VALID) {
        if (extra_window >= STEP_US) {
            extra_window = 0;
            radio->frame.window[0] = radio->window;
            radio->frame.window[1] = radio->window >> 16;
        }
    } else if (radio->widen + extra_window + STEP_US < LIMIT_US) {
        unsigned width = radio->window + 2 * (extra_window + STEP_US);
        if (le_advance_window(slot, STEP_US, width))
            extra_window += STEP_US;
        /* Read the width back, without a use for it. */
        (void)radio->frame.window[1];
        (void)radio->frame.window[0];
    }
}

static void finish_slot(LeSlot *slot)
{
    complete_event(slot);
    le_arbitrate();
    LeRadio *radio = slot->radio;
    set_next_priority(radio);
    apply_latency(slot);
    radio = slot->radio;
    if (!radio->initialized && radio->frame.event_count)
        radio->initialized = 1;
    else {
        if (radio->state == LE_PERIPHERAL)
            track_window(slot);
        radio->rx_valid &= ~VALID;
    }
    if (slot->power_control)
        power_request_sleep();
}

INTERRUPT void le_event_irq(void)
{
    LeExchange *memory = &le_controller.exchange;
    for (int i = 0; i < LE_SLOTS; ++i) {
        LeSlot *slot = le_slot(i);
        unsigned enabled = LE_PORT->enable;
        unsigned pending = LE_PORT->pending;
        unsigned mask = 1u << i;
        if ((enabled & mask) & pending) {
            LE_PORT->clear |= mask;
            finish_slot(slot);
        }
        unsigned events = LE_PORT->event_pending;
        if ((events & mask) & LE_PORT->event_enable)
            LE_PORT->event_enable |= 1u << (i + LE_RX_INTERRUPT);
    }

    if (LE_PORT->status & LE_WAKE_PENDING) {
        LE_PORT->status |= LE_WAKE_ACKNOWLEDGE;
        /* Only allocated slots have a nonzero entry in the hardware table. */
        for (unsigned i = 0; i < LE_INSTANCES; ++i)
            if (memory->instances[i] && le_slot(i)->power_control)
                power_cancel_sleep();
    }
}
