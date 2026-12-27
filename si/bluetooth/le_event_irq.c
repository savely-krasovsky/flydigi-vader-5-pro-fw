/* Event handling and RX completion share the RF section with the anchor
 * operations. RX completion branches back to le_hold within this section. */
#pragma code_seg(".text.le.radio")

#include "bluetooth/le_scheduler.h"
#include "bluetooth/le_slot.h"
#include "bluetooth/le_timing.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"
#include "driver/power.h"

enum { VALID = 1, HELD = 32, LEVEL = 31, HIGH = 30, LOW = 19 };

static void complete_event(LeSlot *slot)
{
    struct LeExtended *extended = slot->extended;
    LeRadio *radio = slot->radio;
    if (extended)
        return;
    if (!radio)
        return;
    if (radio->consecutive)
        --radio->consecutive;
    switch (radio->state) {
        case LE_ADVERTISING: {
            le_anchor_write(slot, 3, UINT16_MAX);
            unsigned bank = radio->frame.tx_toggle & 1;
            le_prepare_tx(slot, radio->tx[0], bank);
            le_prepare_tx(slot, radio->tx[1], bank ^ 1);
            break;
        }
        case LE_CENTRAL:
        case LE_PERIPHERAL:
            if (radio->instant_valid) {
                uint16_t event = radio->frame.event_count;
                if ((uint16_t)(radio->instant - event - 1) >= 0x7ffe) {
                    radio->instant_valid = 0;
                    radio->instant = 0;
                    le_set_priority(radio, 28);
                }
            }
            if (radio->callbacks && radio->callbacks->event)
                radio->callbacks->event(radio->context, radio->frame.event_count);
            break;
    }
}

static void set_next_priority(LeRadio *radio)
{
    unsigned state = radio->state;
    uint8_t previous = radio->priority;
    radio->priority &= HELD | LEVEL;
    switch (state) {
        case LE_ADVERTISING:
            le_set_priority(radio, 26);
            return;
        case LE_CENTRAL:
        case LE_PERIPHERAL:
            break;
        default:
            return;
    }

    /* Bit zero marks a successful reception. The upper bits count
     * consecutive events without a packet. */
    uint8_t status = radio->rx_valid;
    if (!(status & VALID))
        status += 2;
    else
        status &= VALID;
    radio->rx_valid = status;
    if (radio->latency && !radio->latency_state) {
        if (status >= 2)
            le_set_priority(radio, HIGH);
        return;
    }
    if (radio->control.next != &radio->control) {
        le_set_priority(radio, HIGH);
    } else if (status >= 8) {
        le_set_priority(radio, HIGH);
    } else if (radio_all_sleeping()) {
        le_set_priority(radio, LOW);
    } else if (radio->data.next != &radio->data) {
        le_set_priority(radio, HIGH);
    } else {
        uint8_t priority = previous & LEVEL;
        if (priority == HIGH && ((previous & HELD) || !(status & VALID)))
            return;
        if (priority < 20)
            priority = HIGH;
        else
            priority = priority < 26 ? LOW : priority - 1;
        le_set_priority(radio, priority);
    }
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
        slot->radio->latency_state = 0;
        le_anchor_write(slot, 2, (uint16_t)le_anchor_read(slot, 2) | (1u << 11));
        le_anchor_write(slot, 9, (uint16_t)le_anchor_read(slot, 9) | (1u << 6));
    }
}

/* Both slots use the same accumulator in the original controller. */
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
        /* The SDK traces the programmed width. Reading the frame still
         * takes place when the trace itself is disabled. */
        uint16_t high = radio->frame.window[1];
        uint16_t low = radio->frame.window[0];
        (void)high;
        (void)low;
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

static inline unsigned le_wake_pending(void)
{
    enum { WAKE_PENDING = 1 << 7 };
    return LE_PORT->status & WAKE_PENDING;
}

INTERRUPT void le_event_irq(void)
{
    enum { ACK_WAKE = 1 << 6 };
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
            LE_PORT->event_enable |= 1u << (i + 8);
    }

    if (le_wake_pending()) {
        LE_PORT->status |= ACK_WAKE;
        /* Only allocated slots have a nonzero entry in the hardware table. */
        for (unsigned i = 0; i < LE_INSTANCES; ++i)
            if (memory->instances[i] && le_slot(i)->power_control)
                power_cancel_sleep();
    }
}
