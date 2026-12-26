#include "driver/shutdown.h"
#include "driver/board_power.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/rtc_gpio.h"
#include "driver/sfc.h"
#include "driver/spi_regs.h"
#include "reconstruction/ram.h"
#include "system/task.h"
#include <string.h>

void shutdown_signal(void)
{
    controller.stopping = 1;
    task_delay(1);
    rtc_pullup(0, false);
    rtc_pulldown_disable(0);
    rtc_digital(0, true);
    rtc_trigger_low();
}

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
