#include "apps/gamepad/include/motors.h"

/* This SI revision has no local motor driver. In Switch mode Main
 * receives the cached levels on the next exchange. */
unsigned motor_output(unsigned left, unsigned right)
{
    (void)right;
    return left;
}
