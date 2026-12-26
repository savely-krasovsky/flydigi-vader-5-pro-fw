#include "driver/board_power.h"
#include "driver/br23.h"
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
