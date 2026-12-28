#include "driver/devices.h"
#include "driver/charger_start.h"
#include "driver/charger_state.h"

/* Only the charger has a device node in this build. It is initialized
 * at startup and has no open operation. */
static const char charger_name[] = "charge";
static const DeviceOps charger_ops = {.init = charger_start};
REGISTER_DEVICE(charger_device) = {charger_name, &charger_ops, &charger_config};
