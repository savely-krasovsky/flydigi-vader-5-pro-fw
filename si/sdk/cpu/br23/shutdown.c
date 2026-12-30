#include "driver/shutdown.h"
#include "driver/br23.h"
#include "driver/charger.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "driver/regulator.h"
#include "cpu/br23/sfc.h"
#include "driver/spi_regs.h"
#include "cpu/br23/wake_source.h"
#include "driver/wakeup.h"
#include "cpu/br23/wakeup_state.h"
#include "kernel/interrupt.h"
#include <stdbool.h>
#include <string.h>

/* All registers of the radio and audio analog blocks. */
enum { WIRELESS_ANALOG_BYTES = 244 };

enum { MAX_OFF_ATTEMPTS = 100 };

static uint8_t off_attempts;

/* The final PMU writes run from RAM with the serial flash clock off.
 * On a powered board the loop ends when the PMU cuts the supply. */
__attribute__((section(".ram_code.power"))) _Noreturn void shutdown_power_off(void)
{
    shutdown_prepare();
    off_attempts = 0;
    if ((p33_rx_1byte(P3_LDO5V_CON) & SUPPLY_ENABLE) &&
        (p33_rx_1byte(P3_LDO5V_CON) & SUPPLY_EDGE_WAKE)) {
        /* The input has already changed: its edge will not come. */
        bool falling = p33_rx_1byte(P3_LDO5V_CON) & SUPPLY_FALLING;
        bool present = p33_rx_1byte(P3_LDO5V_CON) & SUPPLY_DETECTED;
        if (falling != present)
            p33_or_1byte(P3_PR_PWR, PMU_RESET);
    }

    for (;;) {
        CLOCK_CONTROL0 |= CLOCK_RC_ENABLE | CLOCK_RC_FAST;
        CLOCK_CONTROL0 &= ~CLOCK_MAIN_OSCILLATOR;
        memset((void *)WIRELESS_ANALOG, 0, WIRELESS_ANALOG_BYTES);
        ADC_CONTROL = 0;
        ADC_CONTROL = 0;
        USB_CONTROL = 0;
        PLL_CONTROL = 0;
        PLL_CONTROL1 = 0;
        board_disconnect_usb();
        sfc_sleep();
        PMU_CONTROL &= ~PMU_HOLD_FLASH_PINS;
        p33_tx_1byte(P3_FSPG_CON, 0);
        GPIO_D->direction = 0xffff;
        GPIO_D->pullup = 0;
        GPIO_D->pulldown = 0;
        GPIO_D->digital = 0;
        GPIO_D->digital_high = 0;
        p33_tx_1byte(P3_ANA_LAT, 0xff);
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
        p33_tx_1byte(P3_ANA_LAT, 0xff);
        p33_tx_1byte(P3_WKUP_CPND, 0xff);
        PMU_CONTROL |= PMU_POWER_DOWN;
        POWER_CONTROL |= POWER_DOWN_CORE;
        if (++off_attempts > MAX_OFF_ATTEMPTS)
            p33_or_1byte(P3_PR_PWR, PMU_RESET);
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
    p33_and_1byte(P3_WDT_CON, (uint8_t)~WATCHDOG_ENABLE);
    p33_and_1byte(P3_VLD_KEEP, (uint8_t)~KEEP_FLASH);
    p33_and_1byte(P3_ANA_CON2, (uint8_t)~VCM_DETECT);
    chg_reg_set(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    chg_reg_set(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    p33_and_1byte(P3_VLVD_CON, (uint8_t)~LOW_VOLTAGE_DETECT);
    P33_CON_SET(P3_LVCMP_CON, P33_FIELD(SUPPLY_REFERENCE), 1);
    p33_tx_1byte(P3_ANA_KEEP, 0);
    p33_tx_1byte(P3_LP_TMR0_CON, 0);
    p33_tx_1byte(P3_LP_TMR1_CON, 0);
    p33_tx_1byte(P3_LP_PRP0, 0);
    p33_tx_1byte(P3_LP_PRP1, 0);
    p33_tx_1byte(P3_LP_STB0_STB1, 0);
    p33_tx_1byte(P3_LP_STB2_STB3, 0);
    p33_tx_1byte(P3_LP_STB4_STB5, 0);
    p33_tx_1byte(P3_LP_STB6, 0);
    p33_or_1byte(P3_IVS_SET, 0x20);
    p33_and_1byte(P3_PMU_CON0, 0xfe);
    p33_or_1byte(P3_PMU_CON0, 1);
    p33_or_1byte(P3_PMU_CON0, 2);
    p33_or_1byte(P3_ANA_CON0, RC_250K_ENABLE);
    p33_tx_1byte(P3_PMU_CON1, 0);
    p33_tx_1byte(P3_LP_TMR0_CLK, 0);
    p33_tx_1byte(P3_PMU_CON4, 1);
    P33_CON_SET(P3_OSL_CON, P33_FIELD(0xff), 0);
    P33_CON_SET(P3_ANA_CON4, P33_FIELD(PMU_ADC_INPUT), 0);
    p33_and_1byte(P3_ANA_CON4, (uint8_t)~PMU_DETECT_ENABLE);
    p33_tx_1byte(P3_LRC_CON0, 0);
    p33_tx_1byte(P3_LRC_CON1, 0);
    p33_and_1byte(P3_ANA_CON1, (uint8_t)~WLDO06_ENABLE);
    return wake_sources();
}
