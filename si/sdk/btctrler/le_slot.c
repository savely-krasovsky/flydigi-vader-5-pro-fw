#include "sdk/btctrler/le_slot.h"
#include "sdk/btctrler/le_queue.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/le_timing.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_sleep.h"
#include "kernel/fault.h"
#include "kernel/heap.h"
#include <string.h>

LeSlot *le_slot_alloc(void)
{
    for (int i = 0; i < LE_SLOTS; ++i) {
        if (le_controller.exchange.instances[i])
            continue;
        LeSlot *slot = &le_controller.exchange.slots[i];
        memset(slot, 0, sizeof *slot);
        for (uint8_t word = 0; word < ANCHOR_WORDS; ++word)
            le_anchor_write(slot, word, 0);
        return slot;
    }
    cpu_assert_debug();
}

LeRadio *le_radio_alloc(void)
{
    for (int i = 0; i < LE_SLOTS; ++i) {
        LeRadio *radio = &le_controller.exchange.radios[i];
        if (!radio->in_use) {
            memset(radio, 0, sizeof *radio);
            radio->in_use = 1;
            return radio;
        }
    }
    cpu_assert_debug();
}

void le_attach(uint8_t index, LeRadio *radio)
{
    le_controller.exchange.instances[index] = le_offset(radio) | ANCHOR_VALID;
}

void le_standby(LeSlot *slot)
{
    slot->radio->state = LE_STANDBY;
    le_disable(slot);
}

static void setup_frame(LeSlot *slot)
{
    enum { ADV_PACKETS = 3, ADV_SPACING_SLOTS = 8 };
    enum { GAIN_SHIFT = 8, GAIN_BITS = 63 };
    LeRadio *radio = slot->radio;
    /* The radio observes each halfword write in exchange RAM. */
    volatile LeFrame *frame = &radio->frame;
    frame->anchor = 0;
    frame->bit_offset = 0;
    frame->adv_index = ADV_PACKETS << LE_ADV_COUNT_SHIFT | ADV_SPACING_SLOTS * BT_SLOT_US;
    frame->widen[0] = 0;
    frame->widen[1] = 0x51e7;
    le_advertising_access(frame);
    frame->options = 40;
    frame->tx0_pointer = 1;
    frame->tx1_pointer = 1;
    frame->options |= 1 << 9;
    frame->interframe |= 2;
    frame->interframe |= 4;
    frame->rx0_control &= ~LE_BUFFER_FREE;
    frame->rx1_control &= ~LE_BUFFER_FREE;

    /* Read the high half of the gain report before the low half. */
    unsigned high = frame->rssi[3];
    unsigned gain = high << 16 | frame->rssi[2];
    radio->configured_gain = (gain >> GAIN_SHIFT) & GAIN_BITS;
    unsigned level = radio_config.maximum.le;
    if (level >= RADIO_LEVELS)
        level = RADIO_LEVELS - 1;
    radio->configured_power = level;
    frame->tx_power = radio_tx_power(level);
    frame->tx_settings = radio_tx_settings(level);
    frame->pll = RADIO_PLL_CORRECTION(radio_config.oscillator_offset);
    frame->priority = 1 << 8 | LE_PRIORITY_ADVERTISING;
    frame->priority_status = LE_PRIORITY_ADVERTISING;
    frame->tx_toggle = 0;
    frame->rx_toggle = 0;
    frame->tx0_adv = 0;
    frame->tx0_data = LE_ACL_CONTINUATION;
    frame->tx1_adv = 0;
    frame->tx1_data = LE_ACL_CONTINUATION;
    frame->rx_limit = 255;
    frame->frame_spacing = 0x8295;
    frame->filter = 0;
    frame->target[0] = 0;
    frame->target[1] = 0;
    frame->target[2] = 0;
    uint8_t all_channels[5];
    memset(all_channels, 0xff, sizeof all_channels);
    le_set_channels(radio, all_channels);
}

static inline void init_queue(ListHead *head)
{
    head->next = head;
    head->previous = head;
}

LeSlot *le_slot_open(void)
{
    enum { SAVED_REGISTERS = 10 };
    LeSlot *slot = le_slot_alloc();
    slot->radio = le_radio_alloc();
    le_attach(slot - le_controller.exchange.slots, slot->radio);
    setup_frame(slot);
    if (slot->radio) {
        uint32_t *registers = le_allocate(SAVED_REGISTERS * sizeof *registers);
        slot->radio->registers = registers;
        ++le_controller.active_slots;
    }
    LeRadio *radio = slot->radio;
    init_queue(&radio->received);
    init_queue(&radio->data);
    init_queue(&radio->control);
    radio->tx[0] = radio->tx[1] = NULL;
    radio->rx[0] = radio->rx[1] = NULL;
    le_standby(slot);
    return slot;
}

void le_cancel_power(LeSlot *slot)
{
    ListHead *request = slot->power_control;
    if (request) {
        radio_rearm_sleep();
        list_unlink(request);
        free(request);
        slot->power_control = NULL;
    }
}

void le_radio_free(LeRadio *radio)
{
    if (radio)
        radio->in_use = 0;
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
        uint8_t instance = slot - le_controller.exchange.slots;
        le_controller.exchange.instances[instance] = 0;
        --le_controller.active_slots;
        le_radio_free(slot->radio);
        slot->radio = NULL;
    }
    /* Closing a connection lets the paused scan or initiator run again. */
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if (!le_controller.exchange.instances[i])
            continue;
        LeSlot *other = &le_controller.exchange.slots[i];
        LeRadio *peer = other->radio;
        if ((peer->state == LE_SCANNING || peer->state == LE_INITIATING) &&
            peer->substate == LE_SUSPENDED) {
            le_resume(other);
            return;
        }
    }
}
