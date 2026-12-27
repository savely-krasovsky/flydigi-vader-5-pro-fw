#include "lighting/indicator.h"
#include "reconstruction/ram.h"

/* The board's indicator hook samples the shared report and link flags
 * without driving a local LED on this model. */
void indicator_refresh(void)
{
    const volatile Controller *pad = &controller;
    if (!(pad->report_flags & (1u << 9)))
        (void)pad->flags;
}

void indicator_advance(void)
{
    /* Both ends publish the shifted mask before correcting it and
     * changing direction. */
    volatile Controller *pad = &controller;
    if (pad->indicator_reverse) {
        uint8_t next = pad->indicator_mask >> 1;
        pad->indicator_mask = next;
        if (!next) {
            pad->indicator_mask = 2;
            pad->indicator_reverse = 0;
        }
    } else {
        uint8_t next = pad->indicator_mask << 1;
        pad->indicator_mask = next;
        if (next == 16) {
            pad->indicator_mask = 4;
            pad->indicator_reverse = 1;
        }
    }
}

bool indicator_paused(void)
{
    const volatile Controller *pad = &controller;
    return pad->indicator_mode & 1;
}
