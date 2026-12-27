#include "driver/buttons.h"
#include "driver/p33.h"

int buttons_trigger(unsigned channel)
{
    enum { INVALID_CHANNEL = -22 };
    if (channel > 1)
        return INVALID_CHANNEL;
    return (p33_read(R3_PR_IN) >> channel) & 1;
}
