#include "driver/rtc_gpio.h"
#include "driver/p33.h"

/* PR0 and PR1 are bonded out. */
enum { LAST_PIN = 1 };

static void update(uint16_t reg, unsigned pin, bool enable)
{
    if (pin > LAST_PIN)
        return;
    uint8_t value = p33_rx_1byte(reg);
    unsigned mask = 1u << pin;
    if (enable)
        value |= mask;
    else
        value &= ~mask;
    p33_tx_1byte(reg, value);
}

void rtc_digital(unsigned pin, bool enable)
{
    update(R3_PR_DIE, pin, enable);
}

void rtc_pullup(unsigned pin, bool enable)
{
    update(R3_PR_PU, pin, enable);
}

void rtc_pulldown_disable(unsigned pin)
{
    if (pin <= LAST_PIN)
        p33_tx_1byte(R3_PR_PD, p33_rx_1byte(R3_PR_PD) & ~(1u << pin));
}

void rtc_input(unsigned pin)
{
    if (pin <= LAST_PIN)
        p33_tx_1byte(R3_PR_DIR, p33_rx_1byte(R3_PR_DIR) | (1u << pin));
}

void rtc_output_low(unsigned pin)
{
    /* Set the latch before switching the pin to output. */
    update(R3_PR_OUT, pin, false);
    update(R3_PR_DIR, pin, false);
}
