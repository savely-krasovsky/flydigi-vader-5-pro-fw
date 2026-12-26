#include "driver/board_power.h"
#include "driver/buttons.h"
#include "driver/gpio.h"
#include "driver/rtc_gpio.h"
#include "usb/controller.h"

void rtc_trigger_low(void)
{
    p33_write(R3_PR_OUT, p33_read(R3_PR_OUT) & ~1u);
    p33_write(R3_PR_DIR, p33_read(R3_PR_DIR) & ~1u);
}

static inline void switch_low(unsigned mask)
{
    GPIO_A->pulldown &= ~mask;
    GPIO_A->pullup &= ~mask;
    GPIO_A->output &= ~mask;
    GPIO_A->direction &= ~mask;
    GPIO_A->digital |= mask;
}

void buttons_power_off(void)
{
    switch_low(1u << POWER_FIRST);
    switch_low(1u << POWER_SECOND);
}

/* Both USB pins remain digital inputs. Only D+ retains its pull-up. */
static inline void usb_input(unsigned pin, bool pullup)
{
    enum { DP_INPUT = 1u << 2, DP_PULLDOWN = 1u << 4, DP_PULLUP = 1u << 6, DP_DIGITAL = 1u << 9 };
    unsigned line = pin - USB_DP;
    if (pullup)
        USB_IO |= DP_PULLUP << line;
    else
        USB_IO &= ~(DP_PULLUP << line);
    USB_IO &= ~(DP_PULLDOWN << line);
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    USB_IO |= DP_INPUT << line;
    USB_IO |= DP_DIGITAL << line;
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

    BOARD_ISOLATE_PINS(GPIO_A, UINT16_MAX);
    /* PB2 is the only pin that retains its pull and input settings. */
    BOARD_ISOLATE_PINS(GPIO_B, UINT16_MAX & ~(1u << 2));
    BOARD_ISOLATE_PINS(GPIO_C, UINT16_MAX);

    usb_input(USB_DP, true);
    usb_input(USB_DM, false);
    buttons_power_off();
}
