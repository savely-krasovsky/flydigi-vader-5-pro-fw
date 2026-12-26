#include "driver/rtc_gpio.h"
#include "driver/p33.h"
#include "driver/buttons.h"

int buttons_trigger(unsigned channel)
{
    enum { INVALID_CHANNEL = -22 };
    if (channel > 1)
        return INVALID_CHANNEL;
    return (p33_read(R3_PR_IN) >> channel) & 1;
}

static void update(uint16_t reg, unsigned pin, bool enable)
{
    if (pin > 1)
        return;
    uint8_t value = p33_read(reg);
    unsigned mask = 1u << pin;
    if (enable)
        value |= mask;
    else
        value &= ~mask;
    p33_write(reg, value);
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
    if (pin <= 1)
        p33_write(R3_PR_PD, p33_read(R3_PR_PD) & ~(1u << pin));
}

void rtc_input(unsigned pin)
{
    if (pin <= 1)
        p33_write(R3_PR_DIR, p33_read(R3_PR_DIR) | (1u << pin));
}

void rtc_trigger_low(void)
{
    p33_write(R3_PR_OUT, p33_read(R3_PR_OUT) & ~1u);
    p33_write(R3_PR_DIR, p33_read(R3_PR_DIR) & ~1u);
}
