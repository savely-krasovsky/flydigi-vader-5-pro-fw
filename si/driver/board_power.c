#include "driver/board_power.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/rtc_gpio.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "driver/wakeup.h"
#include "usb/device.h"

enum { PA6 = 1u << 6, USB_WAKE = 2 };

static void isolate(Gpio *port)
{
    port->direction |= 0xffff;
    port->pullup &= ~0xffffu;
    port->pulldown &= ~0xffffu;
    port->digital &= ~0xffffu;
}

void board_sleep_enter(unsigned stage)
{
    if (stage == 1) {
        GPIO_A->direction &= ~PA6;
        GPIO_A->output &= ~PA6;
        return;
    }
    wake_enable(USB_WAKE);
    usb_suspend();
    isolate(GPIO_A);
    /* Preserve PB1. PB0 retains its direction but loses the pulls. */
    GPIO_B->direction |= 0x1fffc;
    GPIO_B->pullup &= 0xfffe0002;
    GPIO_B->pulldown &= 0xfffe0002;
    GPIO_B->digital &= 0xfffe0002;
    isolate(GPIO_C);
    /* Both sequences target port C. Port D carries the flash signals. */
    isolate(GPIO_C);
}

void board_sleep_exit(uint32_t usec)
{
    (void)usec;
    GPIO_A->direction &= ~PA6;
    GPIO_A->output |= PA6;
    usb_resume();
}

static void power_switches_low(void)
{
    for (unsigned pin = 8; pin <= 9; pin++) {
        unsigned mask = 1u << pin;
        GPIO_A->pulldown &= ~mask;
        GPIO_A->pullup &= ~mask;
        GPIO_A->output &= ~mask;
        GPIO_A->direction &= ~mask;
        GPIO_A->digital |= mask;
    }
}

void board_power_off(void)
{
    rtc_pullup(0, false);
    rtc_pulldown_disable(0);
    rtc_digital(0, true);
    rtc_trigger_low();
    rtc_pullup(1, false);
    rtc_pulldown_disable(1);
    rtc_digital(1, false);
    rtc_input(1);

    isolate(GPIO_A);
    /* PB2 is the only pin that retains its pull and input settings. */
    GPIO_B->direction |= 0xfffb;
    GPIO_B->pullup &= ~0xfffbu;
    GPIO_B->pulldown &= ~0xfffbu;
    GPIO_B->digital &= ~0xfffbu;
    isolate(GPIO_C);

    gpio_pullup(USB_DP, true);
    gpio_pulldown(USB_DP, false);
    gpio_input(USB_DP);
    gpio_digital(USB_DP, true);
    gpio_pullup(USB_DM, false);
    gpio_pulldown(USB_DM, false);
    gpio_input(USB_DM);
    gpio_digital(USB_DM, true);
    power_switches_low();
}

void board_power_setup(void)
{
    power.enter = board_sleep_enter;
    power.exit = board_sleep_exit;
    power.power_off = board_power_off;
    power.off_mode = 0;
    records_load_settings();
    wake_configure(&wake_profiles[controller.wake_variant == WAKE_ALTERNATE ? 0 : 1]);
    if ((p33_read(P3_PINR_CON) & 1) && p33_read(P3_WKUP_MAP) == 58)
        p33_update(P3_PINR_CON, 2, 1, 0);
}

void board_disconnect_usb(void)
{
    usb_disable();
}

_Noreturn void board_boot_service(void)
{
    enum { BOOT_SERVICE = 2 };
    nvram_set_boot_state(BOOT_SERVICE);
    p33_and(P3_ANA_LAT, 0xff);
    POWER_CONTROL |= RESET_CPU;
    for (;;) {
    }
}
