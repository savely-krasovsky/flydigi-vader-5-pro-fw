#include "system/init.h"
#include "bluetooth/radio_config.h"
#include "storage/sd_mount.h"
#include "storage/router.h"
#include "system/event.h"

const EarlyFunction early_services[EARLY_SERVICES] = {sd_default_offset};

int radio_defaults(void)
{
    radio_set_fixed_power();
    return 0;
}

const StartupFunction system_services[SYSTEM_SERVICES] = {radio_defaults, event_start, sd_start};
const StartupFunction storage_services[STORAGE_SERVICES] = {records_start};
