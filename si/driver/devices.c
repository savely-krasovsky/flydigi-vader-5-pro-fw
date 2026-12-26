#include "driver/devices.h"
#include "driver/charger.h"

/* Only the charger has a device node in this build. It is initialized
 * at startup and has no open operation. */
static const char charger_name[] = "charge";
static const DeviceOps charger_ops = {.init = charger_start};
const DeviceNode devices[DEVICE_COUNT] = {
    [DEVICE_CHARGER] = {charger_name, &charger_ops, &charger_config}};
