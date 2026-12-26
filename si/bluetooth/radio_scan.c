#include "bluetooth/radio_scan.h"
#include "bluetooth/radio_config.h"
#include "driver/br23.h"
#include "driver/delay.h"

enum { PLL_HIGH = 1, PLL_LOW = 2, MIN_FREQUENCY = 74, MAX_FREQUENCY = 167 };

static void select_bank(unsigned bank)
{
    WIRELESS_ANALOG[11] &= ~(127u << 22);
    WIRELESS_ANALOG[11] |= (bank & 127u) << 22;
}

static void tune(unsigned frequency)
{
    WIRELESS_ANALOG[12] &= ~0xffu;
    WIRELESS_ANALOG[12] |= frequency;
}

static unsigned read_lock(void)
{
    WIRELESS_ANALOG[9] &= ~0x80u;
    delay(5 * radio_config.cycles_per_us);
    WIRELESS_ANALOG[9] |= 0x80;
    delay(60 * radio_config.cycles_per_us);
    unsigned status = WIRELESS_ANALOG[30];
    status |= WIRELESS_ANALOG[30];
    status |= WIRELESS_ANALOG[30];
    return (status >> 1) & 3;
}

/* Probe the middle, then both ends of each group of sixteen banks. */
static unsigned first_bank(void)
{
    for (unsigned start = 0; start < 128; start += 16) {
        select_bank(start + 7);
        unsigned middle = read_lock();
        select_bank(start);
        unsigned low = read_lock();
        select_bank(start + 15);
        unsigned high = read_lock();
        if (middle != high || middle != low)
            return start + 15;
    }
    return 15;
}

static void measure_banks(void)
{
    uint8_t *limit = radio_config.bank_limit;
    unsigned lower = MIN_FREQUENCY;
    unsigned previous = MIN_FREQUENCY;
    limit[31] = first_bank();
    for (unsigned i = 0; i < 31; ++i) {
        select_bank(limit[31] - i);
        unsigned upper = lower;
        for (;;) {
            tune(upper);
            unsigned state = read_lock();
            if (state == PLL_HIGH)
                break;
            if (state == PLL_LOW)
                lower = upper;
            if (upper == MAX_FREQUENCY)
                break;
            ++upper;
        }
        limit[i] = (previous + lower + 3) / 2;
        previous = upper;
    }
}

void radio_scan_banks(void)
{
    WIRELESS_ANALOG[11] = 0x0dd527fd;
    WIRELESS_ANALOG[12] = 0xd177;
    WIRELESS_ANALOG[10] |= 0x20;
    WIRELESS_ANALOG[21] &= ~0x380u;
    WIRELESS_ANALOG[21] |= 0x80;
    tune(79);
    measure_banks();

    tune(155);
    unsigned bank = radio_pll_bank(155);
    select_bank(bank);
    WIRELESS_ANALOG[10] &= ~0x20u;
    WIRELESS_ANALOG[11] = 0x6526 | ((bank & 127u) << 22);
    WIRELESS_ANALOG[12] = 0x019c0377;
    WIRELESS_ANALOG[13] = 0x255555;
    WIRELESS_ANALOG[9] |= 0x20;
    delay(150 * radio_config.cycles_per_us);
    WIRELESS_ANALOG[9] |= 0x80;
}
