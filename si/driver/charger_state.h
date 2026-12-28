#ifndef SI_DRIVER_CHARGER_STATE_H
#define SI_DRIVER_CHARGER_STATE_H

#include "driver/charger.h"

/* Codes of the charger registers. */
enum { CHARGE_4202_MV = 8, CHARGE_FULL_15_MA = 4 };

/* off_filter counts periods of the input timer without a supply. */
typedef struct {
    uint8_t enabled, power_on, full_voltage, full_current, current, pulldown;
    uint16_t off_filter;
} ChargerConfig;

_Static_assert(sizeof(ChargerConfig) == 8 && offsetof(ChargerConfig, off_filter) == 6,
               "charger settings");

typedef struct {
    const ChargerConfig *config;
    volatile uint8_t online;
    volatile uint8_t ready;
    uint8_t input_state;
    uint16_t input_samples;
    uint16_t off_samples;
    uint16_t keep_samples;
    uint16_t full_samples;
    uint8_t full_retry;
    volatile uint32_t input_timer;
    volatile uint32_t full_timer;
    volatile uint8_t input_power;
    volatile uint8_t active;
    uint8_t control1;
    uint8_t control2;
    uint8_t wakeup;
} ChargerState;

extern ChargerState charger_state;
extern ChargerConfig charger_config;
extern uint8_t charger_control;

#endif
