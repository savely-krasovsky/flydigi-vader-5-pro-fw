/* A small link client with a sparse ten-bit lookup table and a running
 * history. Only the check-development image includes this module. */
#include "driver/devices.h"
#include "system/app_core.h"
#include "system/malloc.h"
#include "system/init.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "system/timer.h"
#include <stdint.h>

enum { WINDOW = 16, ACTION_SAMPLE = 3 };
static const uint16_t sample_table[1024] = {[0] = 7, [511] = 91, [1023] = 4095};
static const uint16_t *sample_levels;
static uint16_t sequence = 1;
static uint16_t total;

static unsigned sample_ticks;

static void sample_tick(void *argument)
{
    ++*(volatile unsigned *)argument;
}

SYS_HI_TIMER_ADD(sample_tick, &sample_ticks, 6);

static unsigned sample_starts;

static int sample_start(void)
{
    ++sample_starts;
    return 0;
}

platform_initcall(sample_start);

static int sample_init(const struct dev_node *node, void *context)
{
    (void)node;
    const uint16_t **levels = context;
    *levels = sample_table;
    return 0;
}

static uint8_t sample_idle(void)
{
    return total == 0;
}

static const struct device_operations sample_ops = {.init = sample_init};
REGISTER_DEVICE(sample_node) = {"sample", &sample_ops, &sample_levels};
REGISTER_LP_TARGET(sample_target) = {"sample", sample_idle};

static int sample_transition(struct application *app, enum app_state state, struct intent *intent)
{
    (void)intent;
    if (state == APP_STA_CREATE) {
        app->private_data = zalloc(WINDOW * sizeof(uint16_t));
        if (!app->private_data)
            return -1;
    } else if (state == APP_STA_DESTROY) {
        free(app->private_data);
        app->private_data = NULL;
        sequence = 1;
        total = 0;
    }
    return 0;
}

static const struct application_operation sample_app_ops = {.state_machine = sample_transition};
REGISTER_APPLICATION(sample_app) = {
    .state = APP_STA_DESTROY,
    .action = ACTION_SAMPLE,
    .name = "sample",
    .ops = &sample_app_ops,
};

int sample_select(int enable)
{
    if (!enable && get_current_app() != &sample_app)
        return 0;
    struct intent intent = {.name = "sample", .action = enable ? ACTION_SAMPLE : ACTION_BACK};
    return start_app(&intent);
}

uint32_t sample_report(unsigned index)
{
    uint16_t *samples = sample_app.private_data;
    if (!samples || !sample_levels || index >= sizeof sample_table / sizeof sample_table[0])
        return 0;

    unsigned slot = sequence % WINDOW;
    total -= samples[slot];
    samples[slot] = sample_levels[index];
    total += samples[slot];
    return (uint32_t)sequence++ << 16 | total;
}

unsigned sample_mean(unsigned count)
{
    const uint16_t *samples = sample_app.private_data;
    if (!samples || count == 0 || count > WINDOW)
        return 0;

    unsigned sum = 0;
    for (unsigned i = 1; i <= count; ++i)
        sum += samples[(sequence - i) % WINDOW];
    return sum / count;
}
