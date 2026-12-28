#ifndef SI_SYSTEM_CABLE_H
#define SI_SYSTEM_CABLE_H

#include <stdint.h>

/* The USB connection as the rest of the firmware sees it. usb/standard.c sets
 * linked when a host configures the device, and the applications clear it.
 * phase is how far the Switch handshake over USB has come: switch/ advances
 * it, and a new configuration starts it again. */
typedef struct {
    uint8_t phase;
    volatile uint8_t linked;
} CableState;

const CableState *cable_state(void);
void cable_set_linked(uint8_t value);
void cable_set_phase(uint8_t value);

#endif
