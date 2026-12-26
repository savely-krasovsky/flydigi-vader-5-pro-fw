#include "bluetooth/sniff.h"
#include "bluetooth/classic_clock.h"
#include "system/fault.h"
#include <stdlib.h>

enum { COLLISION_WINDOW = 36, TARGET_SEPARATION = 64 };

uint16_t sniff_next(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (!sniff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (sniff->timing & 2)
        clock ^= 1u << 26;
    int remaining = sniff->offset - (int)(clock % sniff->interval);
    if (remaining < 0)
        remaining += sniff->interval;
    return remaining;
}

uint16_t sniff_separation(LmpConnection *first, LmpConnection *second)
{
    /* The first window remains the reference while both clocks are sampled. */
    SniffConnection *window = first->sniff;
    if (!window || !second->sniff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if (window->interval != second->sniff->interval)
        return 0;
    int a = sniff_next(first);
    int b = sniff_next(second);
    int distance = abs(a - b);
    if (distance > window->interval / 2) {
        if (a > b)
            b += window->interval;
        else
            a += window->interval;
        distance = abs(a - b);
    }
    if (distance >= COLLISION_WINDOW)
        return 0;
    if (a + TARGET_SEPARATION > b)
        return a + TARGET_SEPARATION - b;
    return TARGET_SEPARATION - b + a + window->interval;
}
