#include "driver/power_state.h"
/* Wake acknowledgements remain callable while flash is suspended. */
#pragma code_seg(".ram_code.power")

void power_cancel_sleep(void)
{
    power.suspended = 0;
}
