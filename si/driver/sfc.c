#include "driver/sfc.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"

enum { CACHE_READY = 1u << 5, SFC_BUSY = 1u << 31, HOLD_PINS = 1u << 14, FLASH_LINES = 15 };

void sfc_stop(void)
{
    while (!(CACHE_CONTROL & CACHE_READY)) {
    }
    while (SFC->control & SFC_BUSY) {
    }
    SFC->control &= ~SFC_ENABLE;
}

void sfc_set_rate(uint8_t divider)
{
    critical_enter();
    sfc_stop();
    SFC->divider = divider;
    SFC->control |= SFC_ENABLE;
    interrupt_unlock();
}

unsigned flash_route(void)
{
    return (IO_MAP0 >> 16) & 3;
}

void sfc_suspend(void)
{
    sfc_stop();
    if (!flash_route()) {
        FlashPins *pins = &controller.flash_pins;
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
    PMU_CONTROL |= HOLD_PINS;
}

void sfc_resume(void)
{
    PMU_CONTROL &= ~HOLD_PINS;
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

void sfc_prepare_rom(void)
{
    enum { PERIPHERAL_DIVIDER = 3 };
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~(7u << 8)) | (PERIPHERAL_DIVIDER << 8);
    rom_sfc_suspend(0);
}
