#include "bluetooth/le_scheduler.h"
#include "bluetooth/le_slot.h"
#include "bluetooth/le_rx.h"
#include "bluetooth/packet_pool.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { VALID = 1, HELD = 32, LEVEL = 31, HIGH = 30, LOW = 19 };

static bool connected(const LeRadio *radio)
{
    return radio->state == LE_CENTRAL || radio->state == LE_PERIPHERAL;
}

static void complete_event(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    if (radio->consecutive)
        --radio->consecutive;
    if (connected(radio)) {
        unsigned event = radio->frame.event_count;
        if (radio->instant_valid && (uint16_t)(radio->instant - event - 1) >= 0x7ffe) {
            radio->instant_valid = 0;
            radio->instant = 0;
            le_set_priority(radio, 28);
        }
        if (radio->callbacks && radio->callbacks->event)
            radio->callbacks->event(radio->context, event);
    } else if (radio->state == LE_ADVERTISING) {
        le_anchor_write(slot, 3, UINT16_MAX);
        unsigned bank = radio->frame.tx_toggle & 1;
        le_prepare_tx(slot, radio->tx[0], bank);
        le_prepare_tx(slot, radio->tx[1], bank ^ 1);
    }
}

static void set_next_priority(LeRadio *radio)
{
    unsigned previous = radio->priority;
    radio->priority &= HELD | LEVEL;
    if (radio->state == LE_ADVERTISING) {
        le_set_priority(radio, 26);
        return;
    }
    if (!connected(radio))
        return;

    /* Bit zero marks a successful reception. The upper bits count
     * consecutive events without a packet. */
    if (radio->rx_valid & VALID)
        radio->rx_valid = VALID;
    else
        radio->rx_valid += 2;

    if (radio->latency && !radio->latency_state) {
        if (radio->rx_valid >= 2)
            le_set_priority(radio, HIGH);
        return;
    }
    if (radio->control.next != &radio->control || radio->rx_valid >= 8) {
        le_set_priority(radio, HIGH);
    } else if (radio_all_sleeping()) {
        le_set_priority(radio, LOW);
    } else if (radio->data.next != &radio->data) {
        le_set_priority(radio, HIGH);
    } else {
        unsigned priority = previous & LEVEL;
        if (priority == HIGH && ((previous & HELD) || !(radio->rx_valid & VALID)))
            return;
        if (priority < 20)
            le_set_priority(radio, HIGH);
        else
            le_set_priority(radio, priority >= 26 ? priority - 1 : LOW);
    }
}

static void apply_latency(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    if (!connected(radio) || !radio->latency)
        return;
    if (radio->tx[0] || radio->tx[1] || !(radio->rx_valid & VALID))
        le_hold(radio, 1);
    if (radio->hold) {
        --radio->hold;
        le_latency_disable(slot);
    } else {
        radio->latency_state = 0;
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
    uint32_t width = radio->window;
    if (radio->rx_valid & VALID) {
        if (extra_window < STEP_US)
            return;
        extra_window = 0;
    } else {
        if (extra_window + radio->widen + STEP_US >= LIMIT_US)
            return;
        unsigned clock = le_clock(slot);
        unsigned elapsed = LE_SLOT_PHASE & 1023;
        unsigned delay = LE_RX_DELAY & 255;
        int offset = (int16_t)le_anchor_read(slot, 7);
        if (offset & 0x800)
            offset |= -2048;
        int phase = (uint16_t)(BT_SLOT_US - elapsed - delay) + offset;

        /* Advance the anchor by one step and widen symmetrically.
         * Crossing a 625 us slot boundary also adjusts the slot count. */
        int shift = -STEP_US;
        unsigned carry = (phase >= BT_SLOT_US && phase < BT_SLOT_US + STEP_US) ||
                         (phase >= 0 && phase < STEP_US);
        if (phase < STEP_US - BT_SLOT_US) {
            carry = 1;
            shift += BT_SLOT_US;
        }
        if (carry >= clock)
            return;
        le_anchor_write(slot, 16, carry);
        le_anchor_write(slot, 7, (int16_t)(offset + shift) | 0x8000);
        extra_window += STEP_US;
        width += 2 * extra_window;
    }
    radio->frame.window[0] = width;
    radio->frame.window[1] = width >> 16;
}

static void finish_slot(LeSlot *slot)
{
    if (!slot->extended && slot->radio)
        complete_event(slot);
    le_arbitrate();
    LeRadio *radio = slot->radio;
    set_next_priority(radio);
    apply_latency(slot);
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
    enum { WAKE_PENDING = 1 << 7, ACK_WAKE = 1 << 6 };
    LeExchange *memory = &le_controller.exchange;
    for (unsigned i = 0; i < LE_SLOTS; ++i) {
        unsigned mask = 1u << i;
        unsigned enabled = LE_PORT->enable;
        if (enabled & LE_PORT->pending & mask) {
            LE_PORT->clear |= mask;
            finish_slot(&memory->slots[i]);
        }
        unsigned events = LE_PORT->event_pending;
        if (events & LE_PORT->event_enable & mask)
            LE_PORT->event_enable |= mask << 8;
    }

    if (LE_PORT->status & WAKE_PENDING) {
        LE_PORT->status |= ACK_WAKE;
        for (unsigned i = 0; i < LE_SLOTS; ++i)
            if (memory->instances[i] && memory->slots[i].power_control)
                power_cancel_sleep();
    }
}

unsigned le_next_slot(void)
{
    enum { RESERVED = 1 << 6, GUARD = 4, ANCHOR_BUSY = 2, HELD_SLOT = 0x55aa };
    enum { MIN_LEAD = 3, MAX_LEAD = 13 };
    if (!le_controller.active_slots)
        return UINT32_MAX;

    LeExchange *memory = &le_controller.exchange;
    int i;
    LeRadio *first;
    uint8_t highest = 0;
    unsigned blocked = 0;
    for (i = 0; i < LE_SLOTS; ++i) {
        if (!memory->instances[i])
            continue;
        first = memory->slots[i].radio;
        unsigned priority = first->priority;
        if (priority >= RESERVED)
            return 0;
        if (priority & HELD)
            blocked = HELD_SLOT;
        if ((priority & LEVEL) > highest)
            highest = priority & LEVEL;
    }

    unsigned available = UINT32_MAX;
    /* The clock may reload between two reads. In that case retry the
     * scan and retain the tightest deadline seen so far. */
    bool reloaded;
    do {
        if (LE_PORT->status & ANCHOR_BUSY)
            return blocked;
        reloaded = false;
        for (i = 0; i < LE_SLOTS; ++i) {
            if (!memory->instances[i])
                continue;
            LeSlot *slot = &memory->slots[i];
            unsigned start = le_clock(slot);
            if (start && start <= GUARD)
                return blocked;
            unsigned now = le_clock(slot);
            if (!start && now > start) {
                reloaded = true;
                break;
            }
            if (now <= GUARD)
                return blocked;
            now -= GUARD;
            if (available > now) {
                first = slot->radio;
                available = now;
            }
        }
    } while (reloaded);

    if (available == UINT32_MAX)
        return UINT32_MAX;
    /* The earliest deadline owns the reservation, even if another slot
     * supplied the highest priority. A hold also needs three clear slots. */
    uint8_t *priority = &first->priority;
    if (blocked) {
        if (highest != HIGH || available < MIN_LEAD || available > MAX_LEAD ||
            (LE_PORT->status & ANCHOR_BUSY))
            return blocked;
        *priority = (*priority & (HELD | LEVEL)) | RESERVED;
        return 0;
    }
    if (highest == HIGH && available <= MAX_LEAD) {
        *priority = (*priority & (HELD | LEVEL)) | RESERVED;
        return 0;
    }
    if (LE_PORT->status & ANCHOR_BUSY)
        available = 0;
    return available;
}

void le_radio_start(void)
{
    BT_LE_ENABLE |= 1;
    LE_CONTROL = 1;
    LE_PORT->event_trigger = 0x1801;
    LeExchange *memory = &le_controller.exchange;
    BT_LE_BASE = (uintptr_t)memory;
    BT_LE_END = (uintptr_t)(memory + 1);
    memset((void *)memory->instances, 0, sizeof memory->instances);
    controller.le_rx = packet_pool_init(memory->receive_pool, sizeof memory->receive_pool);
    controller.le_tx = packet_pool_init(memory->transmit_pool, sizeof memory->transmit_pool);
    interrupt_register(IRQ_LE_EVENT, 2, le_event_irq);
    interrupt_register(IRQ_LE_RX, 2, le_rx_irq);

    LE_CONTROL |= 1u << 13;
    LE_CONTROL |= 1u << 14;
    LE_CONTROL &= ~(1u << 4);
    LE_CONTROL = (LE_CONTROL & ~0x1f00u) | 0xc00;
    LE_TX_PHASE = (LE_TX_PHASE & ~1023u) | 120;
    LE_TX_PHASE |= 0xf000;
    LE_SLOT_PHASE = (LE_SLOT_PHASE & ~1023u) | 100;
    LE_TURNAROUND = (LE_TURNAROUND & ~255u) | 90;
    LE_TURNAROUND = (LE_TURNAROUND & ~0xff00u) | (120u << 8);
    LE_RX_DELAY = (LE_RX_DELAY & ~255u) | 30;
    LE_GUARD = (LE_GUARD & ~255u) | 10;
    LE_GUARD = (LE_GUARD & ~0xff00u) | (10u << 8);
}

void le_radio_stop(void)
{
    /* The hardware has eight instance registers. Only indices 0 and 1
     * have backing slots on this board. Shutdown skips the first. */
    for (unsigned i = 1; i < LE_INSTANCES; ++i) {
        if (le_controller.exchange.instances[i])
            le_slot_close(&le_controller.exchange.slots[i]);
    }
    if (controller.le_tx && controller.le_rx) {
        packet_pool_clear(controller.le_tx);
        packet_pool_clear(controller.le_rx);
    }
    LE_CONTROL = 0;
}
