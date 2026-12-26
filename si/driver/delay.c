#include "driver/delay.h"

/* The radio uses this loop before the scheduler owns the hardware timers. */
void delay(unsigned count)
{
    while (count--)
        __builtin_pi32v2_nop();
}
