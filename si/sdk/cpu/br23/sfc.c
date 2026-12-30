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
    return (JL_IOMAP->CON0 >> 16) & 3;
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
    local_irq_enable();
}

void sfc_sleep(void)
{
    sfc_stop();
    if (!flash_route()) {
        FlashPins *pins = &standby_state.flash_pins;
        pins->digital = JL_PORTD->DIE;
        pins->digital_high = JL_PORTD->DIEH;
        pins->pullup = JL_PORTD->PU;
        pins->pulldown = JL_PORTD->PD;
        pins->high_drive = JL_PORTD->HD0;
        pins->drive = JL_PORTD->HD;
        pins->direction = JL_PORTD->DIR;
        JL_PORTD->PU = (JL_PORTD->PU & ~FLASH_LINES) | FLASH_SELECT;
        JL_PORTD->PD &= ~FLASH_LINES;
        JL_PORTD->DIR |= FLASH_LINES;
        JL_PORTD->DIE &= ~FLASH_LINES;
        JL_PORTD->DIEH &= ~FLASH_LINES;
        JL_PORTD->HD0 |= FLASH_SUPPLY;
        JL_PORTD->HD |= FLASH_SUPPLY;
    }
    PMU_CONTROL |= PMU_HOLD_FLASH_PINS;
}
