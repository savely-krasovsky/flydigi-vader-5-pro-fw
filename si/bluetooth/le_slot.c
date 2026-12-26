#include "bluetooth/le_slot.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/le_timing.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_sleep.h"
#include "system/heap.h"
#include <string.h>

uint8_t le_active_slots;

static void setup_frame(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    frame->anchor = frame->bit_offset = 0;
    frame->adv_index = 0xd388;
    frame->widen[0] = 0;
    frame->widen[1] = 0x51e7;
    le_advertising_access(frame);
    frame->options = 40;
    frame->tx_pointer[0] = frame->tx_pointer[1] = 1;
    frame->options |= 1 << 9;
    frame->interframe |= 6;
    frame->rx_control[0] &= ~1;
    frame->rx_control[1] &= ~1;

    radio->configured_gain = (frame->rssi[2] >> 8) & 63;
    unsigned level = radio_config.maximum.le;
    if (level >= RADIO_LEVELS)
        level = RADIO_LEVELS - 1;
    radio->configured_power = level;
    frame->tx_power = radio_tx_power(level);
    frame->tx_settings = radio_tx_settings(level);
    le_update_compensation(slot);
    frame->priority = 282;
    frame->priority_status = 26;
    frame->tx_toggle = frame->rx_toggle = 0;
    for (unsigned bank = 0; bank < 2; ++bank) {
        frame->tx_adv[bank] = 0;
        frame->tx_data[bank] = 1;
    }
    frame->rx_limit = 255;
    frame->frame_spacing = 0x8295;
    frame->filter = 0;
    frame->target[0] = frame->target[1] = frame->target[2] = 0;
    uint8_t all_channels[5];
    memset(all_channels, 0xff, sizeof all_channels);
    le_set_channels(radio, all_channels);
}

LeSlot *le_slot_open(void)
{
    enum { SAVED_REGISTERS = 10 };
    LeSlot *slot = le_slot_alloc();
    LeRadio *radio = le_radio_alloc();
    slot->radio = radio;
    le_attach(slot - le_exchange.slots, radio);
    setup_frame(slot);
    radio->registers = le_allocate(SAVED_REGISTERS * sizeof(uint32_t));
    ++le_active_slots;
    radio->received.next = radio->received.previous = &radio->received;
    radio->data.next = radio->data.previous = &radio->data;
    radio->control.next = radio->control.previous = &radio->control;
    radio->rx[0] = radio->rx[1] = NULL;
    radio->tx[0] = radio->tx[1] = NULL;
    le_standby(slot);
    return slot;
}

void le_cancel_power(LeSlot *slot)
{
    ListHead *request = slot->power_control;
    if (request) {
        radio_rearm_sleep();
        request->next->previous = request->previous;
        request->previous->next = request->next;
        free(request);
        slot->power_control = NULL;
    }
}

void le_slot_close(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    le_cancel_power(slot);
    le_disable(slot);
    le_dma_release(radio->tx[1]);
    le_dma_release(radio->tx[0]);
    radio->tx[0] = radio->tx[1] = NULL;
    le_dma_release(radio->rx[1]);
    le_dma_release(radio->rx[0]);
    radio->rx[0] = radio->rx[1] = NULL;
    le_queue_clear(&radio->data);
    le_queue_clear(&radio->control);
    le_queue_clear(&radio->received);
    if (slot->radio) {
        le_release(slot->radio->registers);
        le_exchange.instances[slot - le_exchange.slots] = 0;
        --le_active_slots;
        le_radio_free(slot->radio);
        slot->radio = NULL;
    }
    for (unsigned i = 0; i < LE_SLOTS; i++) {
        if (!le_exchange.instances[i])
            continue;
        LeSlot *other = &le_exchange.slots[i];
        LeRadio *peer = other->radio;
        if ((peer->state == LE_SCANNING || peer->state == LE_INITIATING) && peer->substate == 1) {
            le_resume(other);
            return;
        }
    }
}

static uint8_t scan_turn;

void le_arbitrate(void)
{
    enum { GUARD = 3, SCAN_TIME = 11, ANCHOR_BUSY = 2 };
    if (le_active_slots < 2)
        return;

    unsigned available = UINT32_MAX;
    bool scanning = false, initiating = false;
    for (unsigned i = 0; i < LE_SLOTS; ++i) {
        LeSlot *slot = &le_exchange.slots[i];
        if (!le_exchange.instances[i] || !slot->radio)
            continue;
        switch (slot->radio->state) {
            case LE_SCANNING:
            case LE_INITIATING:
                scanning |= slot->radio->state == LE_SCANNING;
                initiating |= slot->radio->state == LE_INITIATING;
                le_suspend(slot);
                if (available > SCAN_TIME)
                    available = SCAN_TIME;
                break;
            case LE_ADVERTISING:
            case LE_CENTRAL:
            case LE_PERIPHERAL: {
                unsigned remaining = 0;
                if (!(LE_PORT->status & ANCHOR_BUSY) && !le_event_pending()) {
                    unsigned clock = le_clock(slot);
                    if (clock > GUARD)
                        remaining = clock - GUARD;
                }
                if (remaining < available)
                    available = remaining;
                break;
            }
        }
    }

    /* Alternate a scan and a connection attempt even if a pending event
     * forces both to stay suspended this time. */
    if (scanning || initiating)
        scan_turn =
            initiating && (!scanning || scan_turn == LE_SCANNING) ? LE_INITIATING : LE_SCANNING;
    if (available < SCAN_TIME)
        return;
    for (unsigned i = 0; i < LE_SLOTS; ++i) {
        LeSlot *slot = &le_exchange.slots[i];
        if (le_exchange.instances[i] && slot->radio &&
            (slot->radio->state == LE_SCANNING || slot->radio->state == LE_INITIATING) &&
            slot->radio->state == scan_turn) {
            le_resume(slot);
            return;
        }
    }
}
