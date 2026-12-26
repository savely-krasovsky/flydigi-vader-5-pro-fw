#include "bluetooth/radio_dc.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_trim.h"
#include "driver/br23.h"
#include <stdlib.h>

enum { CAPTURE_WORDS = 64, WARMUP = 10, LAST_ATTEMPT = 2001 };

static void capture(unsigned channel)
{
    BT_CAPTURE = (CAPTURE_WORDS << 16) | channel;
    while (BT_CAPTURE >> 16) {
    }
}

/* The filter accumulates in a 32-bit register, truncating towards zero
 * after each signed sample. The first DMA word is skipped. */
static int filter_step(int level, int16_t sample)
{
    uint32_t sum = level * 4088u + sample * 8192u;
    return (int32_t)sum / 4096;
}

static int dc_level(const volatile uint32_t *samples)
{
    int level = 0;
    for (unsigned i = CAPTURE_WORDS - 1; i; --i) {
        uint32_t word = samples[i];
        level = filter_step(level, word);
        level = filter_step(level, word >> 16);
    }
    return level / 128;
}

static void clear_trim(void)
{
    WIRELESS_ANALOG[1] &= ~0xffu;
    WIRELESS_ANALOG[1] |= 0;
    WIRELESS_ANALOG[1] &= ~(0xffu << 9);
    WIRELESS_ANALOG[1] |= 0;
}

static void measure_dc(volatile uint32_t *samples)
{
    int level = 0;
    uint16_t trim[2] = {0};
    for (unsigned channel = 0; channel < 2; ++channel) {
        unsigned direction = channel ? 1u << 17 : 1u << 8;
        unsigned shift = channel ? 9 : 0;
        for (unsigned attempt = 0;; ++attempt) {
            int previous = level;
            capture(channel);
            level = dc_level(samples);
            unsigned magnitude = abs(level);
            unsigned step = magnitude > 60 ? 8 : magnitude > 40 ? 4 : magnitude > 20 ? 2 : 1;
            if (level >= 0)
                WIRELESS_ANALOG[1] |= direction;
            else
                WIRELESS_ANALOG[1] &= ~direction;
            trim[channel] += step;
            WIRELESS_ANALOG[1] &= ~(0xffu << shift);
            WIRELESS_ANALOG[1] |= (uint8_t)trim[channel] << shift;
            if (magnitude <= 5 || level * previous < 0) {
                if (abs(level) > abs(previous))
                    --trim[channel];
                break;
            }
            if (attempt == LAST_ATTEMPT) {
                clear_trim();
                break;
            }
        }
    }
    radio_trim.rx_i = trim[0];
    radio_trim.rx_q = trim[1];
}

void radio_measure_rx_dc(void)
{
    volatile uint32_t samples[CAPTURE_WORDS];
    radio_analog_start();
    WIRELESS_ANALOG[2] &= ~0x7000u;
    WIRELESS_ANALOG[2] |= 0x7000;
    WIRELESS_ANALOG[3] &= ~0xf00u;
    WIRELESS_ANALOG[3] |= 0xa01;
    WIRELESS_ANALOG[1] &= ~(1u << 19);
    WIRELESS_ANALOG[2] |= 0x80;
    WIRELESS_ANALOG[2] &= ~(1u << 24);
    BT_MODEM_ENABLE |= 2;
    BT_MODEM_OFFSET |= 1 << 16;
    BT_MODEM_ENABLE |= 16;
    BT_MODEM->filter |= 0;
    BT_MODEM->control &= ~(3u << 26);
    BT_CAPTURE_BASE = (uintptr_t)samples;
    for (unsigned i = 0; i < CAPTURE_WORDS; ++i)
        samples[i] = 0;
    clear_trim();
    WIRELESS_ANALOG[1] |= 1 << 18;
    for (unsigned i = 0; i < WARMUP; ++i)
        capture(0);
    measure_dc(samples);
    BT_MODEM_ENABLE &= ~2u;
    BT_MODEM_OFFSET &= ~(1u << 16);
    BT_MODEM_ENABLE &= ~16u;
    BT_MODEM->control |= 1 << 26;
}
