#include "system/init.h"
#include "bluetooth/radio_config.h"

int radio_defaults(void)
{
    radio_set_fixed_power();
    return 0;
}

early_initcall(radio_defaults);
