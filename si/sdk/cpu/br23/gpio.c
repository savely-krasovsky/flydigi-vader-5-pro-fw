#include "driver/gpio.h"
#include "driver/br23.h"
#include "cpu/br23/usb_pad.h"

void gpio_direction(unsigned pin, bool input)
{
    if (pin < USB_DP) {
        gpio_set_direction(pin, input);
        return;
    }

    /* The stock driver clears USB_CONTROL before selecting GPIO. SI
     * selects GPIO first and preserves the endpoint gates. */
    USB_PAD_GPIO_MODE();
    USB_PAD_SET(pin, USB_PAD_INPUT, input);
}

void gpio_input(unsigned pin)
{
    gpio_direction(pin, true);
}

Gpio *const gpio_ports[] = {GPIO_A, GPIO_B, GPIO_C, GPIO_D};

/* The pins of the debug port, in the order of the field of IO_MAP1. */
enum { DEBUG_ON_USB = 1, DEBUG_ON_PB1_PB2 = 2, DEBUG_ON_PB6_PB7 = 3, DEBUG_OFF = UINT8_MAX };

/* Turn off the input buffers that nothing uses. The pins of the active debug
 * port, of the external memory and of the flash stay connected. */
void gpio_start(void)
{
    enum { PSRAM_PINS = 0x1dc, FLASH_PINS = 0x36 };
    unsigned route = DEBUG_OFF;
    if (DEBUG_CONTROL & 1)
        route = (IO_MAP1 >> 21) & 3;

    GPIO_A->digital = PSRAM_CONTROL & 1 ? PSRAM_PINS : 0;
    GPIO_A->digital_high = 0;
    if (route == DEBUG_ON_PB1_PB2) {
        GPIO_B->digital = 1u << 1 | 1u << 2;
        GPIO_B->digital_high = 1u << 1;
    } else {
        GPIO_B->digital = route == DEBUG_ON_PB6_PB7 ? 1u << 6 | 1u << 7 : 0;
    }
    GPIO_B->digital_high = 1u << 1;
    GPIO_B->digital_high = 1u << 1;
    GPIO_C->digital = 0;
    GPIO_C->digital_high = 0;
    GPIO_D->digital = FLASH_PINS;
    GPIO_D->digital_high = 0;
    if (route != DEBUG_ON_USB) {
        USB_CONTROL = 0;
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL, false);
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL_HIGH, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL_HIGH, false);
    }
}
