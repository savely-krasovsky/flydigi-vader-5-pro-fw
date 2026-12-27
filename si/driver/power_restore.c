#include "driver/power_io.h"
#include "driver/br23.h"
#include "driver/power.h"

enum { CLEAR_PENDING = 1u << 6 };

#pragma code_seg(".text.power.interval")
static void port_restore(Gpio *port, const PortSettings *settings)
{
    port->direction = settings->direction;
    port->digital = settings->digital;
    port->pullup = settings->pullup;
    port->pulldown = settings->pulldown;
}

void power_io_restore(void)
{
    const SavedPeripherals *saved = &power.saved;
    for (unsigned i = 0; i < 5; i++)
        WIRELESS_ANALOG[i] = saved->wireless[i];
    for (unsigned i = 0; i < 3; i++)
        WIRELESS_ANALOG[8 + i] = saved->wireless_aux[i];
    port_restore(GPIO_A, &saved->ports[0]);
    port_restore(GPIO_B, &saved->ports[1]);
    port_restore(GPIO_C, &saved->ports[2]);
    port_restore(GPIO_D, &saved->ports[3]);
    USB_IO = saved->usb_io;
    USB_CONTROL = saved->usb_control;
    USB_CONTROL1 = saved->usb_control1;
    USB_IO1 = saved->usb_io1;
    ADC_CONTROL = saved->adc;
    ADC_CONTROL |= CLEAR_PENDING;
    DAC_CONTROL7 = saved->dac;
    for (unsigned i = 0; i < 3; i++)
        AUDIO_ADC[i] = saved->audio_adc[i];
    TOUCH_CONTROL[0] = saved->touch[0];
    TOUCH_CONTROL[1] = saved->touch[1];
    LCD_CONTROL = saved->lcd;
    RC_CONTROL = saved->rc_timer;
}
