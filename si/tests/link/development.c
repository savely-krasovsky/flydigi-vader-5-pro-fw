/* A small link client with a sparse ten-bit lookup table and a running
 * history. Only the check-development image includes this module. */
#include "system/init.h"
#include <stdint.h>

enum { WINDOW = 16 };
static const uint16_t level[1024] = {[0] = 7, [511] = 91, [1023] = 4095};
static uint16_t history[WINDOW];
static uint16_t sequence = 1;
static uint16_t total;

static unsigned sample_starts;

static int sample_start(void)
{
    ++sample_starts;
    return 0;
}

platform_initcall(sample_start);

uint32_t sample_report(unsigned index)
{
    if (index >= sizeof level / sizeof level[0])
        return 0;

    unsigned slot = sequence % WINDOW;
    total -= history[slot];
    history[slot] = level[index];
    total += history[slot];
    return (uint32_t)sequence++ << 16 | total;
}

unsigned sample_mean(unsigned count)
{
    if (count == 0 || count > WINDOW)
        return 0;

    unsigned sum = 0;
    for (unsigned i = 1; i <= count; ++i)
        sum += history[(sequence - i) % WINDOW];
    return sum / count;
}
