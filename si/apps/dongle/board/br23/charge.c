#include "board_config.h"
#include "driver/cpu/br23/asm/charge.h"
#include "system/device/device.h"

static struct charge_platform_data charger_config = {
    .charge_en = TCFG_CHARGE_ENABLE,
    .charge_poweron_en = TCFG_CHARGE_POWERON_ENABLE,
    .charge_full_V = TCFG_CHARGE_FULL_V,
    .charge_full_mA = TCFG_CHARGE_FULL_MA,
    .charge_mA = TCFG_CHARGE_MA,
    .ldo5v_pulldown_en = 0,
    .ldo5v_off_filter = 100,
};

REGISTER_DEVICE(charger_device) = {"charge", &charge_dev_ops, &charger_config};
