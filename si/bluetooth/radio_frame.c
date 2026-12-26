#include "bluetooth/exchange.h"
#include "bluetooth/radio_config.h"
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

/* The BR23 SDK groups the Classic gain, power and frame allocator in its
 * classic_rf_code section. LE also uses the shared power tables above. */
#define CLASSIC_RF_CODE __attribute__((section(".text.classic_rf_code")))

/* Convert a signed frequency error to a 20-bit fraction of 24 MHz.
 * Shift in unsigned arithmetic before the signed division. */
#define PLL_CORRECTION(offset) ((int32_t)((0u - (uint16_t)(offset)) << 20) / 24000)

CLASSIC_RF_CODE void radio_gain(RadioFrame *frame, bool automatic, int gain)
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

CLASSIC_RF_CODE void radio_frame_power(RadioFrame *frame, unsigned level)
{
    if (level >= RADIO_LEVELS)
        level = RADIO_LEVELS - 1;
    frame->primary.tx_power = radio_tx_power(level);
    frame->primary.tx_settings = radio_tx_settings(level);
}

CLASSIC_RF_CODE RadioFrame *radio_frame_alloc(void)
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
        frame->link_control[0] = 0x4010;
        frame->link_control[1] = 0x4010;
        frame->esco_rx_status[0] = 0x83;
        frame->esco_rx_status[1] = 0x83;
        frame->rx_limit = 1021;
        frame->tx_header[0] = 0x6007;
        frame->tx_header[1] = 0x6007;
        frame->acl_priority = 0x1414;
        frame->esco_priority = 0x1d1d;
        frame->buffer_control = 0x206c;
        frame->primary.pll = PLL_CORRECTION(radio_config.oscillator_offset);
        radio_gain(frame, false, 15);
        radio_frame_power(frame, 15);
        interrupt_unlock();
        return frame;
    }
    interrupt_unlock();
    return NULL;
}

void radio_frame_calibrate(RadioFrame *frame)
{
    frame->primary.pll = PLL_CORRECTION(radio_config.oscillator_offset);
}
