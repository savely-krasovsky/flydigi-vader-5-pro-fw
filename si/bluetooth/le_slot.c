/* Allocation, attachment and setup share the short-call section. */
#pragma code_seg(".text.le.slot.open")

#include "bluetooth/le_slot.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_timing.h"
#include "bluetooth/radio_config.h"
#include "system/fault.h"
#include <string.h>

enum { ANCHOR_COUNT = 17, ANCHOR_ENABLE = 1 << 15 };

LeSlot *le_slot_alloc(void)
{
    for (int i = 0; i < LE_SLOTS; ++i) {
        if (le_controller.exchange.instances[i])
            continue;
        LeSlot *slot = &le_controller.exchange.slots[i];
        memset(slot, 0, sizeof *slot);
        for (uint8_t word = 0; word < ANCHOR_COUNT; ++word)
            le_anchor_write(slot, word, 0);
        return slot;
    }
    cpu_assert_debug();
    for (;;) {
    }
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
    for (;;) {
    }
}

void le_attach(uint8_t index, LeRadio *radio)
{
    le_controller.exchange.instances[index] = le_offset(radio) | ANCHOR_ENABLE;
}

void le_standby(LeSlot *slot)
{
    slot->radio->state = 0;
    le_disable(slot);
}

static void setup_frame(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    /* The radio observes each halfword write in exchange RAM. */
    volatile LeFrame *frame = &radio->frame;
    frame->anchor = 0;
    frame->bit_offset = 0;
    frame->adv_index = 0xd388;
    frame->widen[0] = 0;
    frame->widen[1] = 0x51e7;
    le_advertising_access(frame);
    frame->options = 40;
    frame->tx0_pointer = 1;
    frame->tx1_pointer = 1;
    frame->options |= 1 << 9;
    frame->interframe |= 2;
    frame->interframe |= 4;
    frame->rx0_control &= ~1;
    frame->rx1_control &= ~1;

    /* Read the high half of the gain report before the low half. */
    unsigned high = frame->rssi[3];
    unsigned gain = high << 16 | frame->rssi[2];
    radio->configured_gain = (gain >> 8) & 63;
    unsigned level = radio_config.maximum.le;
    if (level >= RADIO_LEVELS)
        level = RADIO_LEVELS - 1;
    radio->configured_power = level;
    frame->tx_power = radio_tx_power(level);
    frame->tx_settings = radio_tx_settings(level);
    frame->pll = RADIO_PLL_CORRECTION(radio_config.oscillator_offset);
    frame->priority = 282;
    frame->priority_status = 26;
    frame->tx_toggle = 0;
    frame->rx_toggle = 0;
    frame->tx0_adv = 0;
    frame->tx0_data = 1;
    frame->tx1_adv = 0;
    frame->tx1_data = 1;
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
