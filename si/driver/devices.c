#include "driver/devices.h"
#include "driver/charger_start.h"

static ChargerConfig charger_config = {
    .enabled = 1,
    .power_on = 0,
    .full_voltage = CHARGE_4202_MV,
    .full_current = CHARGE_FULL_15_MA,
    .current = CHARGE_20_MA,
    .pulldown = 0,
    .off_filter = 100,
};

/* Only the charger has a device node in this build. It is initialized
 * at startup and has no open operation. */
static const char charger_name[] = "charge";
REGISTER_DEVICE(charger_device) = {charger_name, &charger_ops, &charger_config};
