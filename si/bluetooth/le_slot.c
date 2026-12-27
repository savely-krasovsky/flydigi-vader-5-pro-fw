#include "bluetooth/le_slot.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_timing.h"
#include "bluetooth/radio_config.h"
#include <string.h>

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
    frame->tx0_pointer = frame->tx1_pointer = 1;
    frame->options |= 1 << 9;
    frame->interframe |= 6;
    frame->rx0_control &= ~1;
    frame->rx1_control &= ~1;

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
    frame->tx0_adv = 0;
    frame->tx0_data = 1;
    frame->tx1_adv = 0;
    frame->tx1_data = 1;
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
    le_attach(slot - le_controller.exchange.slots, radio);
    setup_frame(slot);
    radio->registers = le_allocate(SAVED_REGISTERS * sizeof(uint32_t));
    ++le_controller.active_slots;
    radio->received.next = radio->received.previous = &radio->received;
    radio->data.next = radio->data.previous = &radio->data;
    radio->control.next = radio->control.previous = &radio->control;
    radio->rx[0] = radio->rx[1] = NULL;
    radio->tx[0] = radio->tx[1] = NULL;
    le_standby(slot);
    return slot;
}
