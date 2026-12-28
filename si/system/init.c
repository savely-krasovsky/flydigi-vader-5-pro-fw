#include "system/init.h"
#include "bluetooth/radio_config.h"
#include "storage/sd_mount.h"

const EarlyFunction early_services[EARLY_SERVICES] = {sd_default_offset};

int radio_defaults(void)
{
    radio_set_fixed_power();
    return 0;
}

early_initcall(radio_defaults);
