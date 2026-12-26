#include "bluetooth/le_timing.h"
#include "bluetooth/le_link.h"
#include "bluetooth/radio_config.h"

enum {
    MODE = 2,
    INTERVAL = 3,
    INSTANT = 5,
    ADV_CHANNEL = 6,
    TIMEOUT = 8,
    DATA_CHANNELS = 37,
    SLOT_US = 625,
};

static const uint8_t advertising_offsets[] = {0, 24, 78};

void le_set_channels(LeRadio *radio, const uint8_t channels[5])
{
    /* The synthesizer offsets are in MHz relative to 2402 MHz. The
     * second table contains the enabled data channels in ascending order. */
    LeFrame *frame = &radio->frame;
    unsigned enabled = 0;
    for (unsigned i = 0; i < DATA_CHANNELS; ++i) {
        unsigned offset = 2 * (i + 1) + (i >= 11 ? 2 : 0);
        frame->frequency_index[0][i] = i;
        frame->frequencies[0][i] = offset;
        if (channels[i / 8] & (1 << (i % 8))) {
            frame->frequency_index[1][enabled] = i;
            frame->frequencies[1][enabled] = offset;
            ++enabled;
        }
    }
    for (unsigned i = DATA_CHANNELS; i < LE_CHANNELS; ++i) {
        unsigned offset = advertising_offsets[i - DATA_CHANNELS];
        frame->frequency_index[0][i] = frame->frequency_index[1][i] = i;
        frame->frequencies[0][i] = frame->frequencies[1][i] = offset;
    }
    frame->channel_map[0] = channels[0] | channels[1] << 8;
    frame->channel_map[1] = channels[2] | channels[3] << 8;
    frame->channel_map[2] = (channels[4] & 31) | enabled << 5;
}

void le_set_adv_channels(LeSlot *slot, unsigned channels)
{
    unsigned first = 0, step = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(channels & (1 << i)))
            continue;
        if (first) {
            step = DATA_CHANNELS + i - first;
            break;
        }
        first = DATA_CHANNELS + i;
    }
    unsigned flags = (channels & 1 ? 0 : 0x40) | (channels & 4 ? 0x80 : 0);
    le_anchor_write(slot, ADV_CHANNEL, 0x4000 | step << 8 | flags | first);
}

void le_set_filter(LeRadio *radio, unsigned policy)
{
    enum { FILTER_SCAN = 8, FILTER_CONNECTION = 16 };
    if (policy > 3)
        policy = 0;
    LeFrame *frame = &radio->frame;
    frame->filter = (frame->filter & (uint8_t)~FILTER_SCAN) | ((policy & 1) << 3);
    frame->filter = (frame->filter & (uint8_t)~FILTER_CONNECTION) | ((policy & 2) << 3);
}

void le_set_instant(LeSlot *slot, unsigned event)
{
    LeRadio *radio = slot->radio;
    le_anchor_write(slot, INSTANT, event);
    radio->instant = event;
    radio->instant_valid = 1;
}

void le_set_mode(LeSlot *slot, unsigned mode, unsigned latency, unsigned count)
{
    LeRadio *radio = slot->radio;
    radio->state = mode;
    radio->latency_count = count;
    radio->latency = latency;
    radio->latency_state = 0;
    le_anchor_write(slot, MODE, mode << 12 | latency << 11 | count);
}

void le_set_window(LeRadio *radio, unsigned lead, uint32_t duration)
{
    radio->frame.window[0] = duration;
    radio->frame.window[1] = duration >> 16;
    radio->frame.extended_window = lead;
    radio->window = duration;
}

void le_set_widening(LeRadio *radio, int duration)
{
    radio->frame.widen[0] = duration / SLOT_US;
    radio->frame.widen[1] = (duration % SLOT_US) | 0x5000;
    radio->widen = duration;
}

void le_set_interval(LeSlot *slot, unsigned interval)
{
    le_anchor_write(slot, INTERVAL, interval);
    slot->radio->frame.event_count = 0;
}

void le_clear_timeout(LeSlot *slot)
{
    le_anchor_write(slot, TIMEOUT, 0);
}

void le_adv_timeout(LeSlot *slot)
{
    le_anchor_write(slot, TIMEOUT, 0xc000);
}

void le_update_compensation(LeSlot *slot)
{
    /* Q20 correction relative to the 24 MHz crystal. */
    int32_t scaled = (0u - (uint16_t)radio_config.oscillator_offset) << 20;
    slot->radio->frame.pll = scaled / 24000;
}

void le_prepare_rx(LeRadio *radio, const struct LeReceive *packet, unsigned bank)
{
    radio->frame.rx_pointer[bank != 0] = le_offset(packet->payload);
}
