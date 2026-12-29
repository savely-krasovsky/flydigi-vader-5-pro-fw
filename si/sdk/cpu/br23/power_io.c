#include "cpu/br23/power_io.h"
#include "driver/br23.h"
#include "cpu/br23/power_state.h"

/* RC_CONTROL and ADC_CONTROL */
enum { CLEAR_PENDING = 1u << 6 };

/* The first words of the analog blocks, and those of the regulators. */
enum { WIRELESS_WORDS = 5, WIRELESS_AUX = 8, WIRELESS_AUX_WORDS = 3, AUDIO_ADC_WORDS = 3 };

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
    for (unsigned i = 0; i < WIRELESS_WORDS; i++)
        saved->wireless[i] = WIRELESS_ANALOG[i];
    for (unsigned i = 0; i < WIRELESS_AUX_WORDS; i++)
        saved->wireless_aux[i] = WIRELESS_ANALOG[WIRELESS_AUX + i];
    WIRELESS_ANALOG[0] &= 0xffff0001;
    for (unsigned i = 1; i < WIRELESS_WORDS; i++)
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
    for (unsigned i = 0; i < AUDIO_ADC_WORDS; i++)
        saved->audio_adc[i] = AUDIO_ADC[i];
    DAC_CONTROL7 = 0;
    for (unsigned i = 0; i < AUDIO_ADC_WORDS; i++)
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
    for (unsigned i = 0; i < WIRELESS_WORDS; i++)
        WIRELESS_ANALOG[i] = saved->wireless[i];
    for (unsigned i = 0; i < WIRELESS_AUX_WORDS; i++)
        WIRELESS_ANALOG[WIRELESS_AUX + i] = saved->wireless_aux[i];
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
    for (unsigned i = 0; i < AUDIO_ADC_WORDS; i++)
        AUDIO_ADC[i] = saved->audio_adc[i];
    TOUCH_CONTROL[0] = saved->touch[0];
    TOUCH_CONTROL[1] = saved->touch[1];
    LCD_CONTROL = saved->lcd;
    RC_CONTROL = saved->rc_timer;
}
