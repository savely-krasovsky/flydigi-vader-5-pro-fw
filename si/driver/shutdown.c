#include "driver/shutdown.h"
#include "driver/br23.h"
#include "driver/charger.h"
#include "driver/p33.h"
#include "driver/power_state.h"
#include "driver/regulator.h"
#include "driver/sfc.h"
#include "driver/spi_regs.h"
#include "driver/wake_source.h"
#include "kernel/interrupt.h"
#include <string.h>

enum { HOLD_FLASH_PINS = 1u << 14, ISOLATE = 1u << 4, POWER_DOWN = 1u << 2, RESET = 1u << 4 };

static uint8_t off_attempts;

/* The final PMU writes run from RAM with the serial flash clock off.
 * On a powered board the loop ends when the PMU cuts the supply. */
_Noreturn void shutdown_power_off(void)
{
    shutdown_prepare();
    off_attempts = 0;
    if ((p33_read(P3_LDO5V_CON) & 1) && (p33_read(P3_LDO5V_CON) & 8)) {
        unsigned level = p33_read(P3_LDO5V_CON) >> 1;
        unsigned edge = p33_read(P3_LDO5V_CON) >> 5;
        if ((level ^ edge) & 1)
            p33_or(P3_PR_PWR, RESET);
    }

    for (;;) {
        CLOCK_CONTROL0 |= 3;
        CLOCK_CONTROL0 &= ~(1u << 8);
        memset((void *)WIRELESS_ANALOG, 0, 244);
        ADC_CONTROL = 0;
        ADC_CONTROL = 0;
        USB_CONTROL = 0;
        PLL_CONTROL = 0;
        PLL_CONTROL1 = 0;
        board_disconnect_usb();
        sfc_suspend();
        PMU_CONTROL &= ~HOLD_FLASH_PINS;
        p33_write(P3_FSPG_CON, 0);
        GPIO_D->direction = 0xffff;
        GPIO_D->pullup = 0;
        GPIO_D->pulldown = 0;
        GPIO_D->digital = 0;
        GPIO_D->digital_high = 0;
        p33_write(P3_ANA_LAT, 0xff);
        SPI0->control = 0;
        SPI1->control = 0;
        SPI2->control = 0;
        SD0_CONTROL[0] = 0;
        SD0_CONTROL[1] = 0;
        SD0_CONTROL[2] = 0;
        SD1_CONTROL[0] = 0;
        SD1_CONTROL[1] = 0;
        SD1_CONTROL[2] = 0;
        IIC_CONTROL0 = 0;
        IIC_CONTROL1 = 0;
        PLED_CONTROL = 0;
        p33_write(P3_ANA_LAT, 0xff);
        p33_write(P3_WKUP_CPND, 0xff);
        PMU_CONTROL |= ISOLATE;
        POWER_CONTROL |= POWER_DOWN;
        if (++off_attempts > 100)
            p33_or(P3_PR_PWR, RESET);
    }
}

uint8_t wake_sources(void)
{
    return collect_sources();
}

/* The next stage runs with interrupts masked until the supply drops. */
uint8_t shutdown_prepare(void)
{
    critical_enter();
    regulator_select(POWER_LDO15);
    if (power.power_off)
        power.power_off();
    wake_pins_configure(active_wake);
    p33_and(P3_WDT_CON, 0xef);
    p33_and(P3_VLD_KEEP, 0xfb);
    p33_and(P3_ANA_CON2, 0xf7);
    charger_update(P3_CHG_CON0, 0, 1, 0);
    charger_update(P3_CHG_CON0, 1, 1, 0);
    p33_and(P3_VLVD_CON, 0xfe);
    p33_update(P3_LVCMP_CON, 4, 1, 1);
    p33_write(P3_ANA_KEEP, 0);
    p33_write(P3_LP_TMR0_CON, 0);
    p33_write(P3_LP_TMR1_CON, 0);
    p33_write(P3_LP_PRP0, 0);
    p33_write(P3_LP_PRP1, 0);
    p33_write(P3_LP_STB0_STB1, 0);
    p33_write(P3_LP_STB2_STB3, 0);
    p33_write(P3_LP_STB4_STB5, 0);
    p33_write(P3_LP_STB6, 0);
    p33_or(P3_IVS_SET, 0x20);
    p33_and(P3_PMU_CON0, 0xfe);
    p33_or(P3_PMU_CON0, 1);
    p33_or(P3_PMU_CON0, 2);
    p33_or(P3_ANA_CON0, 0x80);
    p33_write(P3_PMU_CON1, 0);
    p33_write(P3_LP_TMR0_CLK, 0);
    p33_write(P3_PMU_CON4, 1);
    p33_update(P3_OSL_CON, 0, 8, 0);
    p33_update(P3_ANA_CON4, 1, 3, 0);
    p33_and(P3_ANA_CON4, 0xfe);
    p33_write(P3_LRC_CON0, 0);
    p33_write(P3_LRC_CON1, 0);
    p33_and(P3_ANA_CON1, 0xf7);
    return wake_sources();
}
