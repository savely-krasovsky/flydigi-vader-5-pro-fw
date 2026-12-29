#include "sdk/btctrler/radio_scan.h"
#include "sdk/btctrler/radio_analog.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_start.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include "kernel/log.h"

#define ANALOG_DEBUG(...) BR23_DEBUG(log_tag_const_d_Analog, __VA_ARGS__)

enum { PLL_HIGH = 1, PLL_LOW = 2, MIN_FREQUENCY = 74, MAX_FREQUENCY = 167 };

/* A field is cleared before it gets a new value. During a
 * coarse probe the bank offset is selected between the two writes. */
#define PLL_TUNE(frequency)                                                                        \
    do {                                                                                           \
        WIRELESS_ANALOG[ANALOG_TUNE] &= ~TUNE_MASK;                                                \
        WIRELESS_ANALOG[ANALOG_TUNE] |= (frequency);                                               \
    } while (0)
#define PLL_SELECT(bank)                                                                           \
    do {                                                                                           \
        WIRELESS_ANALOG[ANALOG_BANK] &= ~(BANK_MASK << BANK_SHIFT);                                \
        WIRELESS_ANALOG[ANALOG_BANK] |= ((bank) & BANK_MASK) << BANK_SHIFT;                        \
    } while (0)

enum { DETECTOR_OFF_US = 5, DETECTOR_SETTLE_US = 60 };

/* Restart the detector and keep any lock indication from the three samples. */
#define PLL_MEASURE(result)                                                                        \
    do {                                                                                           \
        WIRELESS_ANALOG[ANALOG_DETECTOR] &= ~DETECTOR_ENABLE;                                      \
        delay(DETECTOR_OFF_US * radio_config.cycles_per_us);                                       \
        WIRELESS_ANALOG[ANALOG_DETECTOR] |= DETECTOR_ENABLE;                                       \
        delay(DETECTOR_SETTLE_US * radio_config.cycles_per_us);                                    \
        unsigned status = WIRELESS_ANALOG[ANALOG_LOCK];                                            \
        status |= WIRELESS_ANALOG[ANALOG_LOCK];                                                    \
        status |= WIRELESS_ANALOG[ANALOG_LOCK];                                                    \
        (result) = (status >> LOCK_SHIFT) & 3;                                                     \
    } while (0)

/* Probe the middle, then both ends of each group of sixteen banks. */
static uint8_t first_bank(void)
{
    enum { MIDDLE, LOW, HIGH };
    enum { GROUP_WIDTH = 16, LAST_IN_GROUP = GROUP_WIDTH - 1, CENTER = 7, LAST_CENTER = 120 };
    uint16_t probe, center, lock;
    uint16_t low = 0, high = 0, middle = 0;
    uint16_t selected = 0;

    PLL_TUNE(RADIO_TUNE_BASE);
    for (center = CENTER; center < LAST_CENTER; center += GROUP_WIDTH) {
        for (probe = MIDDLE; probe <= HIGH; ++probe) {
            PLL_SELECT(probe == MIDDLE
                           ? center
                           : center + (probe == LOW ? -CENTER : LAST_IN_GROUP - CENTER));
            PLL_MEASURE(lock);
            if (probe == MIDDLE)
                middle = lock;
            else if (probe == LOW)
                low = lock;
            else
                high = lock;
        }
        if (high != middle || low != middle) {
            selected = center;
            break;
        }
        /* With no transition the final two-bit sample selects group
         * zero once the low nibble is set below. */
        selected = low;
    }
    ANALOG_DEBUG("PLL probes %u", probe);
    return selected | LAST_IN_GROUP;
}

static void measure_banks(void)
{
    uint8_t *limit = radio_config.bank_limit;
    uint8_t previous = MIN_FREQUENCY, upper, lower = MIN_FREQUENCY;
    radio_config.first_bank = first_bank();
    for (unsigned i = 0; i < RADIO_BANK_LIMITS; ++i) {
        uint8_t selected = radio_config.first_bank - i;
        PLL_SELECT(selected);
        ANALOG_DEBUG("PLL bank %u index %u", selected, i);
        upper = lower;
        for (;;) {
            PLL_TUNE(upper);
            unsigned state;
            PLL_MEASURE(state);
            if (state == PLL_HIGH)
                break;
            /* A low indication advances both endpoints. Without one
             * only the upper search bound can reach saturation. */
            if (state == PLL_LOW) {
                lower = upper;
                if (++upper > MAX_FREQUENCY) {
                    lower = upper = MAX_FREQUENCY;
                    break;
                }
            } else if (++upper > MAX_FREQUENCY) {
                upper = MAX_FREQUENCY;
                break;
            }
        }
        limit[i] = (previous + lower + 3) / 2;
        ANALOG_DEBUG("PLL low %u high %u limit %u", lower, upper, limit[i]);
        previous = upper;
    }
}

uint8_t radio_scan_banks(unsigned frequency_mhz)
{
    WIRELESS_ANALOG[ANALOG_BANK] = 0x0dd527fd;
    WIRELESS_ANALOG[ANALOG_TUNE] = 0xd177;
    WIRELESS_ANALOG[ANALOG_SCAN] |= SCAN_ENABLE;
    WIRELESS_ANALOG[21] &= ~0x380u;
    WIRELESS_ANALOG[21] |= 0x80;
    measure_banks();

    uint8_t code = RADIO_TUNE_BASE + frequency_mhz - RADIO_BAND_START_MHZ;
    PLL_TUNE(code);
    uint8_t bank = radio_pll_bank(code);
    PLL_SELECT(bank);
    ANALOG_DEBUG("PLL selected %u", bank);
    WIRELESS_ANALOG[ANALOG_SCAN] &= ~SCAN_ENABLE;
    return bank;
}
