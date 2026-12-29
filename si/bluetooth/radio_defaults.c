#include "bluetooth/radio_config.h"
#include "kernel/init.h"

int radio_defaults(void)
{
    radio_set_default_caps();
    return 0;
}

early_initcall(radio_defaults);
