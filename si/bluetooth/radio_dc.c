#pragma code_seg(".text.bt_rf_code")
#include "bluetooth/radio_dc.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_trim.h"
#include "driver/br23.h"
#include <stdlib.h>

enum { CAPTURE_WORDS = 64, WARMUP = 10, LAST_ATTEMPT = 2001 };

#define ADC_CAPTURE(channel)                                                                       \
    do {                                                                                           \
        BT_CAPTURE = (CAPTURE_WORDS << 16) | (channel);                                            \
        while (BT_CAPTURE >> 16) {                                                                 \
        }                                                                                          \
    } while (0)

/* The filter accumulates in a 32-bit register, truncating towards zero
 * after each signed sample. The first DMA word is skipped. */
#define FILTER_STEP(level, sample) ((int32_t)((level) * 4088u + (int16_t)(sample) * 8192u) / 4096)

static int dc_level(const volatile uint32_t *samples)
{
    int level = 0;
    for (int i = CAPTURE_WORDS - 1; i > 0; --i) {
        uint32_t word = samples[i];
        level = FILTER_STEP(level, word);
        level = FILTER_STEP(level, word >> 16);
    }
    return level / 128;
}

#define CLEAR_RX_TRIM()                                                                            \
    do {                                                                                           \
        WIRELESS_ANALOG[1] &= ~0xffu;                                                              \
        WIRELESS_ANALOG[1] |= 0;                                                                   \
        WIRELESS_ANALOG[1] &= ~(0xffu << 9);                                                       \
        WIRELESS_ANALOG[1] |= 0;                                                                   \
    } while (0)

static void measure_dc(volatile uint32_t *samples)
{
    /* Q starts with the final measured I level as its reference. */
    int level = 0;
    uint16_t i_trim = 0, q_trim = 0;
    for (unsigned channel = 0; channel < 2; ++channel) {
        for (unsigned attempt = 0;; ++attempt) {
            int previous = level;
            ADC_CAPTURE(channel);
            level = dc_level(samples);
            int magnitude = level < 0 ? -level : level;
            unsigned step = magnitude > 60 ? 8 : magnitude > 40 ? 4 : magnitude > 20 ? 2 : 1;
            /* Change the direction first, then replace just the selected
             * eight-bit offset in the shared I/Q register. */
            unsigned mask, trim, shift;
            if (channel == 0) {
                if (level < 0)
                    WIRELESS_ANALOG[1] &= ~(1u << 8);
                else
                    WIRELESS_ANALOG[1] |= (1u << 8);
                i_trim += step;
                trim = i_trim;
                shift = 0;
                mask = ~0xffu;
            } else {
                if (level < 0)
                    WIRELESS_ANALOG[1] &= ~(1u << 17);
                else
                    WIRELESS_ANALOG[1] |= (1u << 17);
                q_trim += step;
                trim = q_trim;
                shift = 9;
                mask = ~(0xffu << 9);
            }
            WIRELESS_ANALOG[1] &= mask;
            WIRELESS_ANALOG[1] |= (uint8_t)trim << shift;
            if (level * level <= 25 || level * previous < 0) {
                if (abs(level) > abs(previous)) {
                    if (channel)
                        --q_trim;
                    else
                        --i_trim;
                }
                break;
            }
            if (attempt == LAST_ATTEMPT) {
                CLEAR_RX_TRIM();
                break;
            }
        }
    }
    radio_trim.rx_i = i_trim;
    radio_trim.rx_q = q_trim;
}

void radio_measure_rx_dc(void)
{
    /* The BR23 ADC buffer has a spare word after the 64-word DMA window.
     * The buffer clear, capture and filter all leave it untouched. */
    volatile uint32_t samples[CAPTURE_WORDS + 1];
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
    CLEAR_RX_TRIM();
    WIRELESS_ANALOG[1] |= 1 << 18;
    for (uint16_t i = 0; i < WARMUP; ++i)
        ADC_CAPTURE(0);
    measure_dc(samples);
    BT_MODEM_ENABLE &= ~2u;
    BT_MODEM_OFFSET &= ~(1u << 16);
    BT_MODEM_ENABLE &= ~16u;
    BT_MODEM->control |= 1 << 26;
}
