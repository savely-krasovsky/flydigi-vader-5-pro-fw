#include "driver/gpio.h"
#include "driver/br23.h"

static Gpio *const gpio_ports[] = {GPIO_A, GPIO_B, GPIO_C, GPIO_D};

static Gpio *gpio_port(unsigned pin)
{
    return pin <= FIRST_RTC_PIN ? gpio_ports[pin >> 4] : NULL;
}

/* D+ and D- share a single pad register. In each pair the low bit
 * selects D+ and the high bit selects D-. */
enum {
    USB_INPUT = 2,
    USB_PULLDOWN = 4,
    USB_PULLUP = 6,
    USB_DIGITAL = 9,
    USB_GPIO_MODE = (1u << 11) | (1u << 8),
    USB_ENABLE = 1u
};

static void usb_pad(unsigned pin, unsigned first_bit, bool on)
{
    unsigned mask = 1u << (pin - USB_DP + first_bit);
    if (on)
        USB_IO |= mask;
    else
        USB_IO &= ~mask;
}

void gpio_input(unsigned pin)
{
    if (pin >= USB_DP) {
        USB_IO |= USB_GPIO_MODE;
        USB_CONTROL &= ~USB_ENABLE;
        usb_pad(pin, USB_INPUT, true);
    } else if (pin < FIRST_RTC_PIN) {
        Gpio *port = gpio_port(pin);
        if (port)
            port->direction |= 1u << (pin & 15);
    }
}

void gpio_pullup(unsigned pin, bool on)
{
    if (pin >= USB_DP)
        usb_pad(pin, USB_PULLUP, on);
    else if (pin < FIRST_RTC_PIN) {
        Gpio *port = gpio_port(pin);
        if (!port)
            return;
        if (on)
            port->pullup |= 1u << (pin & 15);
        else
            port->pullup &= ~(1u << (pin & 15));
    }
}

void gpio_pulldown(unsigned pin, bool on)
{
    if (pin >= USB_DP)
        usb_pad(pin, USB_PULLDOWN, on);
    else if (pin < FIRST_RTC_PIN) {
        Gpio *port = gpio_port(pin);
        if (!port)
            return;
        if (on)
            port->pulldown |= 1u << (pin & 15);
        else
            port->pulldown &= ~(1u << (pin & 15));
    }
}

void gpio_digital(unsigned pin, bool on)
{
    if (pin >= USB_DP)
        usb_pad(pin, USB_DIGITAL, on);
    else if (pin < FIRST_RTC_PIN) {
        Gpio *port = gpio_port(pin);
        if (!port)
            return;
        if (on)
            port->digital |= 1u << (pin & 15);
        else
            port->digital &= ~(1u << (pin & 15));
    }
}

void gpio_direction(unsigned pin, bool input)
{
    if (pin >= USB_DP) {
        USB_IO |= USB_GPIO_MODE;
        USB_CONTROL &= ~USB_ENABLE;
        usb_pad(pin, USB_INPUT, input);
    } else if (pin < FIRST_RTC_PIN) {
        Gpio *port = gpio_port(pin);
        if (!port)
            return;
        if (input)
            port->direction |= 1u << (pin & 15);
        else
            port->direction &= ~(1u << (pin & 15));
    }
}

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
        USB_IO &= ~(1u << 10);
        USB_IO &= ~(1u << 14);
        USB_IO &= ~(1u << 9);
        USB_IO &= ~(1u << 13);
    }
}
