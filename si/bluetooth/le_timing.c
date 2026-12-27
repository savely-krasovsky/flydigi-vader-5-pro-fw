#include "bluetooth/le_timing.h"
#include "bluetooth/le_link.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_sleep.h"

enum {
    MODE = 2,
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
    int i, gap = 0, enabled = 0;
    for (i = 0; i < DATA_CHANNELS; ++i) {
        /* The two data bands start above advertising channels 37 and 38. */
        if (i == 0)
            gap = 0;
        else if (i == 11)
            gap = 2;
        frame->frequency_index[0][i] = i;
        int offset = gap + 2 * (i + 1);
        frame->frequencies[0][i] = offset;
        if (channels[i >> 3] & (1 << (i & 7))) {
            frame->frequency_index[1][enabled] = i;
            frame->frequencies[1][enabled] = offset;
            ++enabled;
        }
    }
    for (i = 0; i < LE_CHANNELS - DATA_CHANNELS; ++i) {
        int index = DATA_CHANNELS + i;
        unsigned offset = advertising_offsets[i];
        frame->frequency_index[0][index] = index;
        frame->frequencies[0][index] = offset;
        frame->frequency_index[1][index] = index;
        frame->frequencies[1][index] = offset;
    }
    frame->channel_map[0] = channels[0] | channels[1] << 8;
    frame->channel_map[1] = channels[2] | channels[3] << 8;
    frame->channel_map[2] = (channels[4] & 31) | enabled << 5;
}

void le_set_adv_channels(LeSlot *slot, uint8_t channels)
{
    uint8_t first = 0, step = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(channels & (1 << i)))
            continue;
        if (first) {
            step = DATA_CHANNELS + i - first;
            break;
        }
        first = DATA_CHANNELS + i;
    }
    uint8_t flags = (channels & 1 ? 0 : 0x40) | (channels & 4 ? 0x80 : 0);
    uint8_t select = flags | first;
    le_anchor_write(slot, ADV_CHANNEL, select | step << 8 | 0x4000);
}

void le_set_filter(LeRadio *radio, unsigned policy)
{
    enum { SCAN_LIST = 1, CONNECTION_LIST = 2 };
    enum { FILTER_SCAN = 8, FILTER_CONNECTION = 16 };
    unsigned connection = 0, scan = 0;
    switch (policy) {
        case SCAN_LIST:
            scan = FILTER_SCAN;
            break;
        case CONNECTION_LIST:
            connection = FILTER_CONNECTION;
            break;
        case SCAN_LIST | CONNECTION_LIST:
            scan = FILTER_SCAN;
            connection = FILTER_CONNECTION;
            break;
    }
    LeFrame *frame = &radio->frame;
    frame->filter = (frame->filter & (uint8_t)~FILTER_SCAN) | scan;
    frame->filter = (frame->filter & (uint8_t)~FILTER_CONNECTION) | connection;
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
    uint16_t offset = le_offset(packet->payload);
    if (!bank)
        radio->frame.rx0_pointer = offset;
    else
        radio->frame.rx1_pointer = offset;
}

bool le_advance_window(LeSlot *slot, unsigned advance, unsigned width)
{
    LeRadio *radio = slot->radio;
    uint16_t carry = advance / BT_SLOT_US;
    int step = advance % BT_SLOT_US;
    unsigned clock = le_clock(slot);
    unsigned elapsed = LE_SLOT_PHASE & 1023;
    unsigned delay = LE_RX_DELAY & 255;
    int16_t offset = le_anchor_read(slot, 7);
    if (offset & 0x800)
        offset |= 0xf800;
    /* Each 625 us boundary crossed needs one more whole slot. */
    int phase = (uint16_t)(BT_SLOT_US - elapsed - delay) + offset;
    if (phase >= BT_SLOT_US && phase - step < BT_SLOT_US) {
        ++carry;
        offset -= step;
    } else if (phase >= 0 && phase < step) {
        ++carry;
        offset -= step;
    } else if (phase < 0 && phase - step < -BT_SLOT_US) {
        ++carry;
        offset += BT_SLOT_US - step;
    } else {
        offset -= step;
    }
    if (carry >= clock)
        return false;
    le_anchor_write(slot, 16, carry);
    le_anchor_write(slot, 7, offset | 0x8000);
    radio->frame.window[0] = width;
    radio->frame.window[1] = width >> 16;
    return true;
}
