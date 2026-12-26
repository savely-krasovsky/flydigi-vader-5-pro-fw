#include "driver/wakeup.h"
#include "driver/p33.h"

static uint8_t wake_mask = 0xff;

void wake_clear(unsigned index)
{
    p33_or(P3_WKUP_CPND, 1u << index);
}

static void enable_pin(unsigned index)
{
    p33_or(P3_WKUP_EN, 1u << index);
}

void wake_enable(unsigned index)
{
    wake_clear(index);
    enable_pin(index);
    wake_mask |= 1u << index;
}

void wake_disable_charger(void)
{
    wake_clear(7);
    p33_and(P3_WKUP_EN, 0x7f);
    wake_mask &= 0x7f;
}
