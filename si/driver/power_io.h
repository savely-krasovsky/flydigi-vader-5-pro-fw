#ifndef SI_POWER_IO_H
#define SI_POWER_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t direction, digital, pullup, pulldown;
} PortSettings;

typedef struct {
    uint32_t wireless[5], wireless_aux[3];
    PortSettings ports[4];
    uint32_t usb_io, usb_control, usb_control1, usb_io1;
    uint32_t adc, dac, audio_adc[3], touch[2], lcd, rc_timer;
} SavedPeripherals;

_Static_assert(sizeof(PortSettings) == 16 && offsetof(SavedPeripherals, ports) == 32, "GPIO");
_Static_assert(sizeof(SavedPeripherals) == 148 && offsetof(SavedPeripherals, adc) == 112 &&
                   offsetof(SavedPeripherals, rc_timer) == 144,
               "retained peripherals");

void power_io_save(void);
void power_io_restore(void);
void rc_timer_enable(bool enable);

#endif
