#ifndef SI_CHARGER_H
#define SI_CHARGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    CHARGE_START,
    CHARGE_CLOSE,
    CHARGE_FULL,
    CHARGE_KEEP,
    CHARGE_INPUT,
    CHARGE_OFF
} ChargeEvent;

void charger_update(uint8_t address, unsigned shift, unsigned width, uint8_t value);
/* Provided by apps/gamepad/, which posts the event to the application. */
void charger_notify(ChargeEvent code);

#endif
