#include "driver/usb_pad.h"
#include "driver/br23.h"

Gpio *const gpio_ports[] = {GPIO_A, GPIO_B, GPIO_C, GPIO_D};

/* Keep the active debug port and the external memory pins connected
 * while disabling unused input buffers. */
void gpio_start(void)
{
    unsigned route = UINT32_MAX;
    if (DEBUG_CONTROL & 1)
        route = (IO_MAP1 >> 21) & 3;

    GPIO_A->digital = PSRAM_CONTROL & 1 ? 0x1dc : 0;
    GPIO_A->digital_high = 0;
    /* The debug pair on PB1/PB2 gets an additional high-threshold
     * write before the two writes common to all routes. */
    if (route == 2) {
        GPIO_B->digital = 6;
        GPIO_B->digital_high = 2;
    } else {
        GPIO_B->digital = route == 3 ? 0xc0 : 0;
    }
    GPIO_B->digital_high = 2;
    GPIO_B->digital_high = 2;
    GPIO_C->digital = 0;
    GPIO_C->digital_high = 0;
    GPIO_D->digital = 0x36;
    GPIO_D->digital_high = 0;
    if (route != 1) {
        USB_CONTROL = 0;
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL, false);
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL_HIGH, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL_HIGH, false);
    }
}
