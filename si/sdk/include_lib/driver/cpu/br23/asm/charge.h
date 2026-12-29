#ifndef SI_BR23_CHARGE_PLATFORM_H
#define SI_BR23_CHARGE_PLATFORM_H

#include <stdint.h>

/* P33 register codes for the voltage, termination current and charge current. */
enum { CHARGE_FULL_V_4202 = 8, CHARGE_FULL_mA_15 = 4, CHARGE_mA_20 = 0 };

/* ldo5v_off_filter adds 2 ms periods to the ten samples without a supply. */
struct charge_platform_data {
    uint8_t charge_en, charge_poweron_en;
    uint8_t charge_full_V, charge_full_mA, charge_mA;
    uint8_t ldo5v_pulldown_en;
    uint16_t ldo5v_off_filter;
};

_Static_assert(sizeof(struct charge_platform_data) == 8, "BR23 charger platform data");

uint8_t get_charge_online_flag(void);

#endif
