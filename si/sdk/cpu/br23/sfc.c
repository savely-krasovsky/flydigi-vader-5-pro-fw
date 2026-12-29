#include "cpu/br23/sfc.h"
#include "cpu/br23/standby_state.h"
#include "kernel/interrupt.h"

/* Both suspend and a divider change stop instruction fetches from flash. */
#pragma code_seg(".ram_code.sfc")

/* PD0 to PD3 are the lines of the flash, with the select on PD3. PD4 feeds
 * the chip. */
enum { FLASH_LINES = 15u, FLASH_SELECT = 1u << 3, FLASH_SUPPLY = 1u << 4 };

unsigned flash_route(void)
{
    return (IO_MAP0 >> 16) & 3;
}

static void sfc_stop(void)
{
    enum { CACHE_READY = 1u << 5 };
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
        GPIO_D->pullup = (GPIO_D->pullup & ~FLASH_LINES) | FLASH_SELECT;
        GPIO_D->pulldown &= ~FLASH_LINES;
        GPIO_D->direction |= FLASH_LINES;
        GPIO_D->digital &= ~FLASH_LINES;
        GPIO_D->digital_high &= ~FLASH_LINES;
        GPIO_D->high_drive |= FLASH_SUPPLY;
        GPIO_D->drive |= FLASH_SUPPLY;
    }
    PMU_CONTROL |= PMU_HOLD_FLASH_PINS;
}
