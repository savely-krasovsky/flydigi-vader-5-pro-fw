#include "driver/gpio.h"
#include "driver/br23.h"
#include "cpu/br23/usb_pad.h"

#define USB_PAD(name, field)                                                                       \
    void name(unsigned pad, bool on)                                                               \
    {                                                                                              \
        USB_PAD_SET(pad + FIRST_RTC_PIN, field, on);                                               \
    }

USB_PAD(usb_pad_input, USB_PAD_INPUT)

static Gpio *gpio_port(unsigned pin)
{
    return pin <= FIRST_RTC_PIN ? gpio_ports[pin / PINS_PER_PORT] : NULL;
}

void gpio_input(unsigned pin)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            USB_PAD_GPIO_MODE();
            usb_pad_input(pin - FIRST_RTC_PIN, true);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (port)
        port->direction |= 1u << (pin % PINS_PER_PORT);
}

USB_PAD(usb_pad_pullup, USB_PAD_PULLUP)

void gpio_pullup(unsigned pin, bool on)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            usb_pad_pullup(pin - FIRST_RTC_PIN, on);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (on)
        port->pullup |= 1u << (pin % PINS_PER_PORT);
    else
        port->pullup &= ~(1u << (pin % PINS_PER_PORT));
}

USB_PAD(usb_pad_pulldown, USB_PAD_PULLDOWN)

void gpio_pulldown(unsigned pin, bool on)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            usb_pad_pulldown(pin - FIRST_RTC_PIN, on);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (on)
        port->pulldown |= 1u << (pin % PINS_PER_PORT);
    else
        port->pulldown &= ~(1u << (pin % PINS_PER_PORT));
}

USB_PAD(usb_pad_digital, USB_PAD_DIGITAL)

void gpio_digital(unsigned pin, bool on)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            usb_pad_digital(pin - FIRST_RTC_PIN, on);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (on)
        port->digital |= 1u << (pin % PINS_PER_PORT);
    else
        port->digital &= ~(1u << (pin % PINS_PER_PORT));
}

void gpio_direction(unsigned pin, bool input)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin < USB_DP)
            return;
        USB_PAD_GPIO_MODE();
        usb_pad_input(pin - FIRST_RTC_PIN, input);
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (input)
        port->direction |= 1u << (pin % PINS_PER_PORT);
    else
        port->direction &= ~(1u << (pin % PINS_PER_PORT));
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
