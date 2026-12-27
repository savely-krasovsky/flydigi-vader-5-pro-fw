#include "feedback/rumble.h"

/* The first tick after the left timeout tests the low bit. When set,
 * the entire latch byte is cleared before either motor advances. */
void rumble_expire_override(MotorLatch *override)
{
    if (override->active & 1)
        override->active = 0;
}
