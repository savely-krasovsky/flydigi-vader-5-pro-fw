#ifndef SI_DRIVER_CHARGER_STATE_H
#define SI_DRIVER_CHARGER_STATE_H

#include "driver/charger_start.h"

typedef struct {
    const struct charge_platform_data *config;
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
extern uint8_t charger_control;

#endif
