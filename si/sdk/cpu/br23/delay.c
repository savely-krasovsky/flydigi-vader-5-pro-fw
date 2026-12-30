#include "driver/delay.h"
#include "cpu/br23/power_state.h"

/* The radio uses this loop before the scheduler owns the hardware timers. */
void delay(unsigned count)
{
    while (count--)
        __builtin_pi32v2_nop();
}

/* The oscillator calibration supplies the loop count per microsecond.
 * Keep this timed delay independent of the suspended system timer. */
__attribute__((section(".ram_code.standby"))) void standby_delay(unsigned usec)
{
    unsigned cycles = low_power_hdl.delay_scale * usec;
    while (cycles--)
        __builtin_pi32v2_nop();
}
