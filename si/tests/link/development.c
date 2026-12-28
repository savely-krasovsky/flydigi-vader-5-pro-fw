/* A small link client with a sparse ten-bit lookup table and a running
 * history. Only the check-development image includes this module. */
#include "driver/devices.h"
#include "system/init.h"
#include "system/sleep.h"
#include <stdint.h>

enum { WINDOW = 16 };
static const uint16_t sample_table[1024] = {[0] = 7, [511] = 91, [1023] = 4095};
static const uint16_t *sample_levels;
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

static int sample_init(const DeviceNode *node, const void *config)
{
    (void)node;
    sample_levels = config;
    return 0;
}

static uint8_t sample_idle(void)
{
    return total == 0;
}

static const DeviceOps sample_ops = {.init = sample_init};
REGISTER_DEVICE(sample_node) = {"sample", &sample_ops, sample_table};
REGISTER_LP_TARGET(sample_target) = {"sample", sample_idle};

uint32_t sample_report(unsigned index)
{
    if (!sample_levels || index >= sizeof sample_table / sizeof sample_table[0])
        return 0;

    unsigned slot = sequence % WINDOW;
    total -= history[slot];
    history[slot] = sample_levels[index];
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
