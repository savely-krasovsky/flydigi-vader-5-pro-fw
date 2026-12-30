#include "driver/devices.h"
#include "driver/cpu/br23/asm/charge.h"

extern struct charge_platform_data charger_config;

/* Only the charger has a device node in this build. It is initialized
 * at startup and has no open operation. */
static const char charger_name[] = "charge";
REGISTER_DEVICE(charger_device) = {charger_name, &charge_dev_ops, &charger_config};
