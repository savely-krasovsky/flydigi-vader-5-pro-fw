#include "include_lib/driver/cpu/br23/asm/charge.h"

struct charge_platform_data charger_config = {
    .charge_en = 1,
    .charge_poweron_en = 0,
    .charge_full_V = CHARGE_FULL_V_4202,
    .charge_full_mA = CHARGE_FULL_mA_15,
    .charge_mA = CHARGE_mA_20,
    .ldo5v_pulldown_en = 0,
    .ldo5v_off_filter = 100,
};
