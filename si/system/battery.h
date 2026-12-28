#ifndef SI_BATTERY_H
#define SI_BATTERY_H

#include "driver/charger.h"
#include <stdint.h>

/* The battery and the charger. battery_tick averages the voltage and turns it
 * into level, 0 to 4, and code, which the serial interface and the Switch
 * send. The applications set charge_status from the events of the charger. */
typedef struct {
    uint8_t level;
    uint8_t code;
    uint8_t sample_time;
    volatile uint8_t charge_level;
    ChargeStatus charge_status;
    uint8_t samples;
    uint32_t sum;
    uint8_t low_windows;
} BatteryState;

/* charge_level: the filtered state of the charger. */
enum { CHARGE_LEVEL_NONE, CHARGE_LEVEL_CHARGING, CHARGE_LEVEL_FULL };

const BatteryState *battery_state(void);
void battery_set_charge_status(ChargeStatus value);
void battery_set_level(uint8_t value);
void battery_set_charge_level(uint8_t value);

void battery_tick(void);

#endif
