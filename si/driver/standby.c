#include "driver/standby.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "driver/sfc.h"
#include "reconstruction/ram.h"

/* The oscillator calibration supplies the loop count per microsecond.
 * Keep this timed delay independent of the suspended system timer. */
void standby_delay(unsigned usec)
{
    unsigned cycles = power.delay_scale * usec;
    while (cycles--)
        __builtin_pi32v2_nop();
}

void standby_voltage(uint8_t level)
{
    p33_write(P3_WLDO06_AUTO, 0x17 | (level << 5));
}

void standby_override(bool enable)
{
    p33_or(enable ? P3_IVS_SET : P3_IVS_CLR, 1u << 4);
}

static void sfc_resume(void)
{
    PMU_CONTROL &= ~SFC_HOLD_PINS;
    if (!flash_route()) {
        const FlashPins *pins = &controller.flash_pins;
        GPIO_D->direction = pins->direction;
        GPIO_D->drive = pins->drive;
        GPIO_D->high_drive = pins->high_drive;
        GPIO_D->pullup = pins->pullup;
        GPIO_D->pulldown = pins->pulldown;
        GPIO_D->digital = pins->digital;
        GPIO_D->digital_high = pins->digital_high;
    }
    SFC->control |= SFC_ENABLE;
}

void standby_enter(void)
{
    enum { START = 1u << 4, WLDO06_ENABLE = 1u << 3 };
    sfc_suspend();
    p33_write(P3_PMU_CON4, 1);
    if (PMU_CONTROL & (1u << 6))
        power.reset_on_wake = 1;
    if (PMU_CONTROL & (1u << 7))
        power.reset_on_wake = 1;

    standby_override(true);
    p33_or(P3_ANA_CON1, WLDO06_ENABLE);
    PMU_CONTROL |= START;
    while (p33_read(P3_PMU_CON5) & 1) {
    }
    /* Allow three instruction cycles for the PMU before restoring VD13. */
    __builtin_pi32v2_nop();
    __builtin_pi32v2_nop();
    __builtin_pi32v2_nop();
    p33_update(P3_ANA_CON6, 0, 3, controller.vd13_level);
    standby_delay(10);
    sfc_resume();
}
