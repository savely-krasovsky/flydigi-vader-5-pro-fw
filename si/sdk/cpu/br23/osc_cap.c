#include "cpu/br23/setup.h"
#include "kernel/init.h"

static int radio_defaults(void)
{
    bt_set_osc_cap(4, 4);
    return 0;
}

early_initcall(radio_defaults);
