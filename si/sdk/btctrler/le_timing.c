#include "sdk/btctrler/le_timing.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_sleep.h"

/* Offsets of the advertising channels from 2402 MHz. */
static const uint8_t advertising_offsets[] = {0, 24, 78};

void le_set_channels(LeRadio *radio, const uint8_t channels[5])
{
    /* The offsets are in MHz from 2402 MHz. The second table contains the
     * enabled data channels in ascending order. */
    enum { AFTER_CHANNEL_38 = 11 };
    LeFrame *frame = &radio->frame;
    int i, gap = 0, enabled = 0;
    for (i = 0; i < LE_DATA_CHANNELS; ++i) {
        /* The two data bands start above advertising channels 37 and 38. */
        if (i == 0)
            gap = 0;
        else if (i == AFTER_CHANNEL_38)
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
    for (i = 0; i < LE_CHANNELS - LE_DATA_CHANNELS; ++i) {
        int index = LE_DATA_CHANNELS + i;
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
    enum { CHANNEL_37 = 1, CHANNEL_39 = 4 };
    enum { WITHOUT_CHANNEL_37 = 1 << 6, WITH_CHANNEL_39 = 1 << 7 };
    uint8_t first = 0, step = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(channels & (1 << i)))
            continue;
        if (first) {
            step = LE_DATA_CHANNELS + i - first;
            break;
        }
        first = LE_DATA_CHANNELS + i;
    }
    uint8_t flags = (channels & CHANNEL_37 ? 0 : WITHOUT_CHANNEL_37) |
                    (channels & CHANNEL_39 ? WITH_CHANNEL_39 : 0);
    uint8_t select = flags | first;
    le_anchor_write(slot, ANCHOR_HOP, select | step << ANCHOR_HOP_SHIFT | 0x4000);
}

void le_set_filter(LeRadio *radio, unsigned policy)
{
    enum { SCAN_LIST = 1, CONNECTION_LIST = 2 };
    unsigned connection = 0, scan = 0;
    switch (policy) {
        case SCAN_LIST:
            scan = LE_FILTER_SCAN;
            break;
        case CONNECTION_LIST:
            connection = LE_FILTER_CONNECTION;
            break;
        case SCAN_LIST | CONNECTION_LIST:
            scan = LE_FILTER_SCAN;
            connection = LE_FILTER_CONNECTION;
            break;
        default:
            break;
    }
    LeFrame *frame = &radio->frame;
    frame->filter = (frame->filter & (uint8_t)~LE_FILTER_SCAN) | scan;
    frame->filter = (frame->filter & (uint8_t)~LE_FILTER_CONNECTION) | connection;
}

void le_set_instant(LeSlot *slot, unsigned event)
{
    LeRadio *radio = slot->radio;
    le_anchor_write(slot, ANCHOR_INSTANT, event);
    radio->instant = event;
    radio->instant_valid = 1;
}

void le_set_mode(LeSlot *slot, unsigned mode, unsigned latency, unsigned count)
{
    enum { MODE_SHIFT = 12 };
    LeRadio *radio = slot->radio;
    radio->state = mode;
    radio->latency_count = count;
    radio->latency = latency;
    radio->latency_state = LE_LATENCY_ALLOWED;
    le_anchor_write(slot, ANCHOR_MODE, mode << MODE_SHIFT | latency * ANCHOR_USE_LATENCY | count);
}

extern inline void le_set_window(LeRadio *radio, unsigned lead, uint32_t duration);

void le_set_widening(LeRadio *radio, int duration)
{
    radio->frame.widen[0] = duration / BT_SLOT_US;
    radio->frame.widen[1] = (duration % BT_SLOT_US) | 0x5000;
    radio->widen = duration;
}

void le_clear_timeout(LeSlot *slot)
{
    le_anchor_write(slot, ANCHOR_TIMEOUT, 0);
}

void le_adv_timeout(LeSlot *slot)
{
    le_anchor_write(slot, ANCHOR_TIMEOUT, 0xc000);
}

void le_update_compensation(LeSlot *slot)
{
    slot->radio->frame.pll = RADIO_PLL_CORRECTION(radio_config.oscillator_offset);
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
    enum { PHASE_BITS = 1023, DELAY_BITS = 255 };
    enum { OFFSET_SIGN = 1 << 11, OFFSET_EXTENSION = 0xf800 };
    LeRadio *radio = slot->radio;
    uint16_t carry = advance / BT_SLOT_US;
    int step = (int)(advance % BT_SLOT_US);
    unsigned clock = le_clock(slot);
    unsigned elapsed = LE_SLOT_PHASE & PHASE_BITS;
    unsigned delay = LE_RX_DELAY & DELAY_BITS;
    int16_t offset = (int16_t)le_anchor_read(slot, ANCHOR_BIT_OFFSET);
    if (offset & OFFSET_SIGN)
        offset = (int16_t)(offset | OFFSET_EXTENSION);
    /* Each slot boundary crossed needs one more whole slot. */
    int phase = (uint16_t)(BT_SLOT_US - elapsed - delay) + offset;
    if ((phase >= BT_SLOT_US && phase - step < BT_SLOT_US) || (phase >= 0 && phase < step)) {
        ++carry;
        offset = (int16_t)(offset - step);
    } else if (phase < 0 && phase - step < -BT_SLOT_US) {
        ++carry;
        offset = (int16_t)(offset + BT_SLOT_US - step);
    } else {
        offset = (int16_t)(offset - step);
    }
    if (carry >= clock)
        return false;
    le_anchor_write(slot, ANCHOR_ADVANCE, carry);
    le_anchor_write(slot, ANCHOR_BIT_OFFSET, offset | ANCHOR_VALID);
    radio->frame.window[0] = width;
    radio->frame.window[1] = width >> 16;
    return true;
}
