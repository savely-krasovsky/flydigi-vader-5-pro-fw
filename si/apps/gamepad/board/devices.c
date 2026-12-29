#include "driver/devices.h"
#include "driver/charger_start.h"

extern struct charge_platform_data charger_config;

/* Only the charger has a device node in this build. It is initialized
 * at startup and has no open operation. */
static const char charger_name[] = "charge";
REGISTER_DEVICE(charger_device) = {charger_name, &charger_ops, &charger_config};
