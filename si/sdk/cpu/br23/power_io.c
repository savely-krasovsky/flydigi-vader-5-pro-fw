#include "cpu/br23/power_io.h"
#include "driver/br23.h"
#include "cpu/br23/power_state.h"

/* JL_LRCT->CON and JL_ADC->CON */
enum { CLEAR_PENDING = 1u << 6 };

/* The first words of the analog blocks, and those of the regulators. */
enum { WIRELESS_WORDS = 5, WIRELESS_AUX = 8, WIRELESS_AUX_WORDS = 3, AUDIO_ADC_WORDS = 3 };

static void port_save(PortSettings *settings, const JL_PORT_FLASH_TypeDef *port)
{
    settings->direction = port->DIR;
    settings->digital = port->DIE;
    settings->pullup = port->PU;
    settings->pulldown = port->PD;
}

void power_io_save(void)
{
    SavedPeripherals *saved = &low_power_hdl.saved;
    for (unsigned i = 0; i < WIRELESS_WORDS; i++)
        saved->wireless[i] = WIRELESS_ANALOG[i];
    for (unsigned i = 0; i < WIRELESS_AUX_WORDS; i++)
        saved->wireless_aux[i] = WIRELESS_ANALOG[WIRELESS_AUX + i];
    WIRELESS_ANALOG[0] &= 0xffff0001;
    for (unsigned i = 1; i < WIRELESS_WORDS; i++)
        WIRELESS_ANALOG[i] = 0;
    WIRELESS_ANALOG[10] &= ~(1u << 24);

    port_save(&saved->ports[0], JL_PORTA);
    port_save(&saved->ports[1], JL_PORTB);
    port_save(&saved->ports[2], JL_PORTC);
    port_save(&saved->ports[3], JL_PORTD);
    saved->usb_io = JL_USB_IO->CON0;
    saved->usb_control = JL_USB->CON0;
    saved->usb_control1 = JL_USB->CON1;
    saved->usb_io1 = JL_USB_IO->CON1;

    saved->adc = JL_ADC->CON;
    /* Both writes are visible on the low-speed bus. */
    JL_ADC->CON = 0;
    JL_ADC->CON = 0;
    saved->dac = JL_ANA->DAA_CON7;
    for (unsigned i = 0; i < AUDIO_ADC_WORDS; i++)
        saved->audio_adc[i] = AUDIO_ADC[i];
    JL_ANA->DAA_CON7 = 0;
    for (unsigned i = 0; i < AUDIO_ADC_WORDS; i++)
        AUDIO_ADC[i] = 0;
    saved->touch[0] = JL_CTM->CON0;
    saved->touch[1] = JL_CTM->CON1;
    JL_CTM->CON0 = 0;
    JL_CTM->CON1 = 0;
    saved->lcd = JL_LCD->CON0;
    JL_LCD->CON0 = 0;
    saved->rc_timer = JL_LRCT->CON;
    JL_LRCT->CON = 0;
    JL_LRCT->CON |= CLEAR_PENDING;
}

static void port_restore(JL_PORT_FLASH_TypeDef *port, const PortSettings *settings)
{
    port->DIR = settings->direction;
    port->DIE = settings->digital;
    port->PU = settings->pullup;
    port->PD = settings->pulldown;
}

void power_io_restore(void)
{
    const SavedPeripherals *saved = &low_power_hdl.saved;
    for (unsigned i = 0; i < WIRELESS_WORDS; i++)
        WIRELESS_ANALOG[i] = saved->wireless[i];
    for (unsigned i = 0; i < WIRELESS_AUX_WORDS; i++)
        WIRELESS_ANALOG[WIRELESS_AUX + i] = saved->wireless_aux[i];
    port_restore(JL_PORTA, &saved->ports[0]);
    port_restore(JL_PORTB, &saved->ports[1]);
    port_restore(JL_PORTC, &saved->ports[2]);
    port_restore(JL_PORTD, &saved->ports[3]);
    JL_USB_IO->CON0 = saved->usb_io;
    JL_USB->CON0 = saved->usb_control;
    JL_USB->CON1 = saved->usb_control1;
    JL_USB_IO->CON1 = saved->usb_io1;
    JL_ADC->CON = saved->adc;
    JL_ADC->CON |= CLEAR_PENDING;
    JL_ANA->DAA_CON7 = saved->dac;
    for (unsigned i = 0; i < AUDIO_ADC_WORDS; i++)
        AUDIO_ADC[i] = saved->audio_adc[i];
    JL_CTM->CON0 = saved->touch[0];
    JL_CTM->CON1 = saved->touch[1];
    JL_LCD->CON0 = saved->lcd;
    JL_LRCT->CON = saved->rc_timer;
}
