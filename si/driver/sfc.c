#include "driver/sfc.h"
#include "driver/sfc_bus.h"
#include "driver/standby_state.h"

enum { FLASH_LINES = 15 };

unsigned flash_route(void)
{
    return (IO_MAP0 >> 16) & 3;
}

void sfc_suspend(void)
{
    sfc_stop();
    if (!flash_route()) {
        FlashPins *pins = &standby_state.flash_pins;
        pins->digital = GPIO_D->digital;
        pins->digital_high = GPIO_D->digital_high;
        pins->pullup = GPIO_D->pullup;
        pins->pulldown = GPIO_D->pulldown;
        pins->high_drive = GPIO_D->high_drive;
        pins->drive = GPIO_D->drive;
        pins->direction = GPIO_D->direction;
        GPIO_D->pullup = (GPIO_D->pullup & ~FLASH_LINES) | 8;
        GPIO_D->pulldown &= ~FLASH_LINES;
        GPIO_D->direction |= FLASH_LINES;
        GPIO_D->digital &= ~FLASH_LINES;
        GPIO_D->digital_high &= ~FLASH_LINES;
        GPIO_D->high_drive |= 1u << 4;
        GPIO_D->drive |= 1u << 4;
    }
    PMU_CONTROL |= SFC_HOLD_PINS;
}
