#include "driver/board_power.h"
#include "driver/wakeup.h"
#include "usb/device.h"

enum { PA6 = 1u << 6, USB_WAKE = 2 };

static void pa6_low(void)
{
    GPIO_A->direction &= ~PA6;
    GPIO_A->output &= ~PA6;
}

void wake_clear(unsigned index)
{
    p33_or(P3_WKUP_CPND, 1u << index);
}

void wake_enable_pin(unsigned index)
{
    p33_or(P3_WKUP_EN, 1u << index);
}

void wake_enable(unsigned index)
{
    wake_clear(index);
    wake_enable_pin(index);
    wake_mask |= 1u << index;
}

void board_sleep_enter(unsigned stage)
{
    if (stage == 1) {
        pa6_low();
        return;
    }
    wake_enable(USB_WAKE);
    usb_suspend();
    BOARD_ISOLATE_PINS(GPIO_A, UINT16_MAX);
    /* Preserve PB1. PB0 retains its direction but loses the pulls. */
    GPIO_B->direction |= 0x1fffc;
    GPIO_B->pullup &= 0xfffe0002;
    GPIO_B->pulldown &= 0xfffe0002;
    GPIO_B->digital &= 0xfffe0002;
    BOARD_ISOLATE_PINS(GPIO_C, UINT16_MAX);
    /* Both sequences target port C. Port D carries the flash signals. */
    BOARD_ISOLATE_PINS(GPIO_C, UINT16_MAX);
}

void board_sleep_exit(uint32_t usec)
{
    (void)usec;
    GPIO_A->direction &= ~PA6;
    GPIO_A->output |= PA6;
    usb_resume();
}
