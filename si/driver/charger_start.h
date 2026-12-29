#ifndef SI_CHARGER_START_H
#define SI_CHARGER_START_H

#include "driver/device.h"
#include <stddef.h>
#include <stdint.h>

/* P33 register codes for the voltage, termination current and charge current. */
enum { CHARGE_4202_MV = 8, CHARGE_FULL_15_MA = 4, CHARGE_20_MA = 0 };

/* Board settings supplied through DeviceNode.config. off_filter counts
 * additional input timer periods without a supply. */
typedef struct {
    uint8_t enabled, power_on, full_voltage, full_current, current, pulldown;
    uint16_t off_filter;
} ChargerConfig;

_Static_assert(sizeof(ChargerConfig) == 8 && offsetof(ChargerConfig, off_filter) == 6,
               "charger settings");

extern const DeviceOps charger_ops;

#endif
