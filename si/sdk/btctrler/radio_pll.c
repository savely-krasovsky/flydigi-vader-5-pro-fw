#include "sdk/btctrler/radio_pll.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_trim.h"
#include "driver/br23.h"

/* The 48 MHz reference sees the doubled channel frequency. A 1 MHz
 * step advances the fractional divider by 2/48. The first step starts
 * at half a channel. Round the fraction to the closest 24-bit value. */
#define PLL_INTEGER(i)  (100 + (i) / 24)
#define PLL_FRACTION(i) ((((2 * ((i) % 24) + 1) << 24) + 24) / 48)

#define PLL_ROW(value, i)                                                                          \
    value(i), value((i) + 1), value((i) + 2), value((i) + 3), value((i) + 4), value((i) + 5),      \
        value((i) + 6), value((i) + 7), value((i) + 8)
#define PLL_TABLE(value)                                                                           \
    {PLL_ROW(value, 0),  PLL_ROW(value, 9),  PLL_ROW(value, 18),                                   \
     PLL_ROW(value, 27), PLL_ROW(value, 36), PLL_ROW(value, 45),                                   \
     PLL_ROW(value, 54), PLL_ROW(value, 63), PLL_ROW(value, 72)}

/* The last two hardware table entries are unused. */
static const int32_t pll_fraction[RADIO_CHANNELS + 2] = PLL_TABLE(PLL_FRACTION);
static const uint8_t pll_integer[RADIO_CHANNELS + 2] = PLL_TABLE(PLL_INTEGER);

/* Two bits of the control word are above the bank of the oscillator. HALF_STEP
 * moves the divider by one half, which keeps the fraction near the middle. */
enum { SETTLE = 150, PLL_BANK_SHIFT = 2, PLL_ENABLE = 1 << 9, HALF_STEP = 1 << 10 };
enum { FRACTION_QUARTER = 1 << 22, FRACTION_HALF = 1 << 23 };

/* The divider word: the integer, then the fraction without its low bits. */
enum { DIVIDER_SHIFT = 20, FRACTION_DROPPED = 4 };

/* The transmit offset that a bare carrier is sent with. */
enum { CARRIER_DC = 0x380 };

void radio_pll_start(void)
{
    BT_PLL_BASE = (uintptr_t)radio_config.pll;
    for (unsigned i = 0; i < RADIO_CHANNELS; ++i) {
        unsigned bank = radio_pll_bank(i + RADIO_TUNE_BASE);
        int32_t fraction = pll_fraction[i];
        unsigned divider = pll_integer[i];
        if (fraction < FRACTION_QUARTER || fraction >= FRACTION_HALF + FRACTION_QUARTER) {
            radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_CONTROL] =
                PLL_ENABLE | (bank << PLL_BANK_SHIFT);
        } else {
            radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_CONTROL] =
                PLL_ENABLE | HALF_STEP | (bank << PLL_BANK_SHIFT);
            if (fraction < FRACTION_HALF) {
                --divider;
                fraction += FRACTION_HALF;
            } else {
                fraction -= FRACTION_HALF;
            }
        }
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_DIVIDER] =
            divider << DIVIDER_SHIFT | fraction >> FRACTION_DROPPED;
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_SETTLE] = SETTLE;
    }
}

void radio_pll_carrier(void)
{
    BT_MODEM->tx_dc &= ~TX_DC_MASK;
    BT_MODEM->tx_dc &= ~(TX_DC_MASK << TX_DC_Q_SHIFT);
    BT_MODEM->tx_dc |= CARRIER_DC;
    BT_MODEM->tx_dc |= CARRIER_DC << TX_DC_Q_SHIFT;
    BT_MODEM->modulation = 0;
    for (unsigned i = 0; i < RADIO_CHANNELS; ++i) {
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_CONTROL] =
            radio_pll_bank(i + RADIO_TUNE_BASE) << PLL_BANK_SHIFT;
        int32_t fraction = pll_fraction[i] - PLL_FRACTION(0);
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_DIVIDER] =
            pll_integer[i] << DIVIDER_SHIFT | fraction >> FRACTION_DROPPED;
        radio_config.pll[i * RADIO_PLL_WORDS + RADIO_PLL_SETTLE] = SETTLE;
    }
}

void radio_pll_restore(void)
{
    BT_MODEM->tx_dc &= ~TX_DC_MASK;
    BT_MODEM->tx_dc &= ~(TX_DC_MASK << TX_DC_Q_SHIFT);
    BT_MODEM->tx_dc |= radio_trim.tx_i & TX_DC_MASK;
    BT_MODEM->tx_dc |= (radio_trim.tx_q & TX_DC_MASK) << TX_DC_Q_SHIFT;
    BT_MODEM->modulation = MODEM_MODULATION;
    radio_pll_start();
}
