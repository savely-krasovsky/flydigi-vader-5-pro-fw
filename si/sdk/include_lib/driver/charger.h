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
/* Board policy and event delivery, supplied by the application. */
void charge_input_init(void);
void charge_input_power(uint8_t present);
void charge_input_closed(void);
void charger_notify(ChargeEvent code);

#endif
