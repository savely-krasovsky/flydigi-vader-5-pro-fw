#include "bluetooth/classic_port.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_link.h"
#include "system/assert.h"
#include "system/interrupt.h"
#include <string.h>

/* Both radio modes select a pair of register words by power level. */
static const uint32_t power_table[RADIO_LEVELS] = {
    0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9,
    0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9,
};
static const uint32_t settings_table[RADIO_LEVELS] = {
    0xf007c2, 0xf00fc2, 0xf01fc2, 0xf03fc2, 0xf07fc2,
    0xf0ffc2, 0xf1ffc2, 0xf3ffc2, 0xf7ffc2, 0xffffc2,
};

uint32_t radio_tx_power(unsigned level)
{
    return power_table[level < RADIO_LEVELS ? level : RADIO_LEVELS - 1];
}

uint32_t radio_tx_settings(unsigned level)
{
    return settings_table[level < RADIO_LEVELS ? level : RADIO_LEVELS - 1];
}

const int8_t gain_offset[] = {-9, -7, -5, -3, -1, 1,  3,  10, 12, 14, 16, 18, 20, 22, 24, 26, 28,
                              30, 32, 34, 34, 36, 38, 37, 39, 41, 43, 45, 47, 49, 50, 53, 55};

/* Sample the two RSSI halfwords in descending order.
 * Power control uses the low sample after the high read. */
enum LinkPowerAdjustment radio_frame_agc(const RadioFrame *frame)
{
    const RadioSettings *settings = &frame->primary;
    (void)settings->rssi[3];
    int8_t level = radio_rssi(settings->rssi[2]);
    enum LinkPowerAdjustment normal = level >= 0 ? POWER_DECREASE : POWER_UNCHANGED;
    return level < -19 ? POWER_INCREASE : normal;
}

/* BR23 uses short calls from frame allocation to gain and power setup. */
#pragma code_seg(".text.classic_rf_code.frame")
void radio_gain(RadioFrame *frame, bool automatic, int gain)
{
    enum { LOW = 800, HIGH = 1100, MAX_GAIN = 15 };
    int8_t level = frame->primary.rx_gain;
    if (automatic) {
        if (frame->primary.rssi[1] < LOW)
            ++level;
        else if (frame->primary.rssi[1] > HIGH)
            level -= 1;
    } else {
        level = gain;
    }
    if (level < 0) {
        frame->primary.rx_gain = 0;
    } else {
        if (level > MAX_GAIN)
            level = MAX_GAIN;
        frame->primary.rx_gain = level;
    }
}

void radio_frame_power(RadioFrame *frame, unsigned level)
{
    if (level >= RADIO_LEVELS)
        level = RADIO_LEVELS - 1;
    frame->primary.tx_power = radio_tx_power(level);
    frame->primary.tx_settings = radio_tx_settings(level);
}

RadioFrame *radio_frame_alloc(void)
{
    interrupt_lock();
    uint8_t allocated = classic_exchange.allocated;
    for (int i = 0; i < RADIO_FRAMES; ++i) {
        unsigned bit = 1u << i;
        if (allocated & bit)
            continue;
        classic_exchange.allocated = allocated | bit;
        RadioFrame *frame = &classic_exchange.frames[i];
        classic_exchange.last_clock[frame - classic_exchange.frames] = 0;
        memset(frame, 0, sizeof *frame);
        frame->link_control_low = 0x4010;
        frame->link_control_high = 0x4010;
        frame->esco_rx_status[0] = 0x83;
        frame->esco_rx_status[1] = 0x83;
        frame->rx_limit = 1021;
        frame->tx_header_low = 0x6007;
        frame->tx_header_high = 0x6007;
        frame->acl_priority = 0x1414;
        frame->esco_priority = 0x1d1d;
        frame->buffer_control = 0x206c;
        frame->primary.pll = RADIO_PLL_CORRECTION(radio_config.oscillator_offset);
        radio_gain(frame, false, 15);
        radio_frame_power(frame, 15);
        interrupt_unlock();
        return frame;
    }
    interrupt_unlock();
    return NULL;
}

#pragma code_seg(".text.classic_rf_code.tx")

void radio_frame_calibrate(RadioFrame *frame)
{
    frame->primary.pll = RADIO_PLL_CORRECTION(radio_config.oscillator_offset);
}

void radio_frame_edr(RadioFrame *frame, uint8_t enable)
{
    if (enable)
        frame->mode |= 8;
    else
        frame->mode &= ~8u;
}

void radio_frame_key(RadioFrame *frame, const uint8_t *key)
{
    for (unsigned i = 0; i < 8; ++i)
        frame->key[i] = key[2 * i] | (key[2 * i + 1] << 8);
}

void radio_frame_encryption(RadioFrame *frame, uint8_t rx, uint8_t tx)
{
    enum { RX_ENABLE = 1 << 15, TX_ENABLE = 1 << 7 };
    frame->link_control_low &= ~(TX_ENABLE | RX_ENABLE);
    frame->link_control_high &= ~(TX_ENABLE | RX_ENABLE);
    unsigned mode = (rx << 15) | (tx << 7);
    frame->link_control_low |= mode;
    frame->link_control_high |= mode;
}

int radio_multiple_links(void)
{
    uint8_t count = 0;
    FOR_EACH_RADIO_LINK(link)
    {
        if (link->frame && !(link->link_flags & LINK_TWS))
            ++count;
    }
    return count > 1;
}

unsigned radio_set_power(RadioLink *link, bool relative, int8_t level)
{
    enum { NORMAL, MINIMUM, MAXIMUM };
    if (relative)
        level += link->power;
    link->power = level;
    unsigned result = NORMAL;
    if (link->power < 0) {
        link->power = 0;
        result = MINIMUM;
    } else if (link->power >= RADIO_LEVELS) {
        link->power = RADIO_LEVELS - 1;
        result = MAXIMUM;
    }
    int limit = radio_config.maximum.classic;
    if (link->power >= limit) {
        link->power = limit;
        result = MAXIMUM;
    }
    uint8_t index = link->power;
    link->frame->primary.tx_power = radio_tx_power(index);
    link->frame->primary.tx_settings = radio_tx_settings(index);
    return result;
}

void radio_tx_prepare(RadioFrame *frame, unsigned slot, const void *payload, unsigned length,
                      unsigned llid, unsigned type)
{
    /* Check the 15-bit DMA offset first, then sample the live exchange
     * base again when publishing this packet to the selected bank. */
    BR23_ASSERT(RADIO_DMA_OFFSET(payload) < 0x7fff);
    frame->tx_pointer[slot] = RADIO_DMA_OFFSET(payload);
    frame->tx_header[slot] = (length << 3) | 4 | llid;
    radio_link_control(frame, slot, type);
}
