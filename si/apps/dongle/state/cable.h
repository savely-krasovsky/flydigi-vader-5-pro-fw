#ifndef SI_SYSTEM_CABLE_H
#define SI_SYSTEM_CABLE_H

#include <stdint.h>

/* The USB connection as the rest of the firmware sees it. The gamepad sets
 * linked in usb/setup.c when the host configures the device.
 * phase tracks the Switch handshake. Each new configuration restarts it. */
typedef struct {
    uint8_t phase;
    volatile uint8_t linked;
} CableState;

const CableState *cable_state(void);
void cable_set_linked(uint8_t value);
void cable_set_phase(uint8_t value);

#endif
