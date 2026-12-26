#include "bluetooth/radio_pll.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_trim.h"
#include "driver/br23.h"

/* The 48 MHz reference sees the doubled channel frequency. A 1 MHz
 * step advances the fractional divider by 2/48. The first step starts
 * at half a channel. Round the fraction to the closest 24-bit value. */
#define PLL_INTEGER(i)  (100 + (i) / 24)
#define PLL_FRACTION(i) ((((2 * ((i) % 24) + 1) << 24) + 24) / 48)

#define PLL_ROW(value, i)                                                                          \
    value(i), value(i + 1), value(i + 2), value(i + 3), value(i + 4), value(i + 5), value(i + 6),  \
        value(i + 7), value(i + 8)
#define PLL_TABLE(value)                                                                           \
    {PLL_ROW(value, 0),  PLL_ROW(value, 9),  PLL_ROW(value, 18),                                   \
     PLL_ROW(value, 27), PLL_ROW(value, 36), PLL_ROW(value, 45),                                   \
     PLL_ROW(value, 54), PLL_ROW(value, 63), PLL_ROW(value, 72)}

/* The last two hardware table entries are unused. */
static const int32_t pll_fraction[RADIO_CHANNELS + 2] = PLL_TABLE(PLL_FRACTION);
static const uint8_t pll_integer[RADIO_CHANNELS + 2] = PLL_TABLE(PLL_INTEGER);

enum { FIRST_BANK = 79, SETTLE = 150, PLL_ENABLE = 1 << 9, HALF_STEP = 1 << 10 };

void radio_pll_start(void)
{
    BT_PLL_BASE = (uintptr_t)radio_config.pll;
    for (unsigned i = 0; i < RADIO_CHANNELS; ++i) {
        unsigned bank = radio_pll_bank(i + FIRST_BANK);
        int32_t fraction = pll_fraction[i];
        unsigned divider = pll_integer[i];
        if (fraction < 0x400000 || fraction >= 0xc00000) {
            radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_CONTROL] = PLL_ENABLE | (bank << 2);
        } else {
            radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_CONTROL] =
                PLL_ENABLE | HALF_STEP | (bank << 2);
            if (fraction < 0x800000) {
                --divider;
                fraction += 0x800000;
            } else {
                fraction -= 0x800000;
            }
        }
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_DIVIDER] = divider << 20 | fraction >> 4;
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_SETTLE] = SETTLE;
    }
}

void radio_pll_carrier(void)
{
    BT_MODEM->tx_dc &= ~0x3ffu;
    BT_MODEM->tx_dc &= ~(0x3ffu << 10);
    BT_MODEM->tx_dc |= 0x380;
    BT_MODEM->tx_dc |= 0x380 << 10;
    BT_MODEM->modulation = 0;
    for (unsigned i = 0; i < RADIO_CHANNELS; ++i) {
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_CONTROL] = radio_pll_bank(i + FIRST_BANK)
                                                                    << 2;
        int32_t fraction = pll_fraction[i] - PLL_FRACTION(0);
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_DIVIDER] =
            pll_integer[i] << 20 | fraction >> 4;
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_SETTLE] = SETTLE;
    }
}

void radio_pll_restore(void)
{
    BT_MODEM->tx_dc &= ~0x3ffu;
    BT_MODEM->tx_dc &= ~(0x3ffu << 10);
    BT_MODEM->tx_dc |= radio_trim.tx_i & 0x3ff;
    BT_MODEM->tx_dc |= (radio_trim.tx_q & 0x3ff) << 10;
    BT_MODEM->modulation = 0x80808080;
    radio_pll_start();
}
