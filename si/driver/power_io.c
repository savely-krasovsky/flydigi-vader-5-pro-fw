#include "driver/power_io.h"
#include "driver/br23.h"
#include "driver/power.h"

enum { CLEAR_PENDING = 1u << 6 };

#pragma code_seg(".text.power.interval")
static void port_save(PortSettings *settings, const Gpio *port)
{
    settings->direction = port->direction;
    settings->digital = port->digital;
    settings->pullup = port->pullup;
    settings->pulldown = port->pulldown;
}

void power_io_save(void)
{
    SavedPeripherals *saved = &power.saved;
    for (unsigned i = 0; i < 5; i++)
        saved->wireless[i] = WIRELESS_ANALOG[i];
    for (unsigned i = 0; i < 3; i++)
        saved->wireless_aux[i] = WIRELESS_ANALOG[8 + i];
    WIRELESS_ANALOG[0] &= 0xffff0001;
    for (unsigned i = 1; i < 5; i++)
        WIRELESS_ANALOG[i] = 0;
    WIRELESS_ANALOG[10] &= ~(1u << 24);

    port_save(&saved->ports[0], GPIO_A);
    port_save(&saved->ports[1], GPIO_B);
    port_save(&saved->ports[2], GPIO_C);
    port_save(&saved->ports[3], GPIO_D);
    saved->usb_io = USB_IO;
    saved->usb_control = USB_CONTROL;
    saved->usb_control1 = USB_CONTROL1;
    saved->usb_io1 = USB_IO1;

    saved->adc = ADC_CONTROL;
    /* Both writes are visible on the low-speed bus. */
    ADC_CONTROL = 0;
    ADC_CONTROL = 0;
    saved->dac = DAC_CONTROL7;
    for (unsigned i = 0; i < 3; i++)
        saved->audio_adc[i] = AUDIO_ADC[i];
    DAC_CONTROL7 = 0;
    for (unsigned i = 0; i < 3; i++)
        AUDIO_ADC[i] = 0;
    saved->touch[0] = TOUCH_CONTROL[0];
    saved->touch[1] = TOUCH_CONTROL[1];
    TOUCH_CONTROL[0] = 0;
    TOUCH_CONTROL[1] = 0;
    saved->lcd = LCD_CONTROL;
    LCD_CONTROL = 0;
    saved->rc_timer = RC_CONTROL;
    RC_CONTROL = 0;
    RC_CONTROL |= CLEAR_PENDING;
}
