#include "driver/gpio.h"
#include "driver/br23.h"
#include "cpu/br23/usb_pad.h"

void gpio_direction(unsigned pin, bool input)
{
    if (pin < USB_DP) {
        gpio_set_direction(pin, input);
        return;
    }

    /* The stock driver clears JL_USB->CON0 before selecting GPIO. SI
     * selects GPIO first and preserves the endpoint gates. */
    USB_PAD_GPIO_MODE();
    USB_PAD_SET(pin, DPIE, input);
}

void gpio_input(unsigned pin)
{
    gpio_direction(pin, true);
}

/* The pins of the debug port, in the order of the field of JL_IOMAP->CON1. */
enum { DEBUG_ON_USB = 1, DEBUG_ON_PB1_PB2 = 2, DEBUG_ON_PB6_PB7 = 3, DEBUG_OFF = UINT8_MAX };

/* Turn off the input buffers that nothing uses. The pins of the active debug
 * port, of the external memory and of the flash stay connected. */
void gpio_start(void)
{
    enum { PSRAM_PINS = 0x1dc, FLASH_PINS = 0x36 };
    unsigned route = DEBUG_OFF;
    if (DEBUG_CONTROL & 1)
        route = (JL_IOMAP->CON1 >> 21) & 3;

    JL_PORTA->DIE = PSRAM_CONTROL & 1 ? PSRAM_PINS : 0;
    JL_PORTA->DIEH = 0;
    if (route == DEBUG_ON_PB1_PB2) {
        JL_PORTB->DIE = 1u << 1 | 1u << 2;
        JL_PORTB->DIEH = 1u << 1;
    } else {
        JL_PORTB->DIE = route == DEBUG_ON_PB6_PB7 ? 1u << 6 | 1u << 7 : 0;
    }
    JL_PORTB->DIEH = 1u << 1;
    JL_PORTB->DIEH = 1u << 1;
    JL_PORTC->DIE = 0;
    JL_PORTC->DIEH = 0;
    JL_PORTD->DIE = FLASH_PINS;
    JL_PORTD->DIEH = 0;
    if (route != DEBUG_ON_USB) {
        JL_USB->CON0 = 0;
        JL_USB_IO->CON0 &= ~BIT(DMDIE);
        JL_USB_IO->CON0 &= ~BIT(DMDIEH);
        JL_USB_IO->CON0 &= ~BIT(DPDIE);
        JL_USB_IO->CON0 &= ~BIT(DPDIEH);
    }
}
