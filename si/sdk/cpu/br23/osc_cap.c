#include "cpu/br23/setup.h"
#include "kernel/init.h"

static int app_chip_set_osc_cap(void)
{
    bt_set_osc_cap(4, 4);
    return 0;
}

early_initcall(app_chip_set_osc_cap);
