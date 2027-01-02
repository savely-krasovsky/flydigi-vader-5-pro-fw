#include "power/battery.h"
#include "driver/cpu/br23/asm/adc_api.h"

static BatteryState battery_values;

enum { WINDOW = 64, FULL = 4 };

/* The averages at which the level goes down and up. */
static const struct {
    uint16_t down_mv, up_mv;
} thresholds[] = {
    {0, 3600}, {3500, 3700}, {3600, 3900}, {3800, 4100}, {4000, UINT16_MAX},
};

/* Each window stores the level, even the same one: battery_set_level can have
 * changed it in between. */
static void update_level(uint32_t sum)
{
    enum { LOW_MV = 3450 };
    uint16_t mv = sum / WINDOW;
    uint8_t level = battery_values.level;
    if (level > FULL) {
        battery_values.level = FULL;
        return;
    }
    if (level == 0 && mv < LOW_MV) {
        battery_values.level = 0;
        battery_values.low_windows++;
        return;
    }
    uint8_t next = level;
    if (mv < thresholds[level].down_mv)
        next = level - 1;
    else if (mv > thresholds[level].up_mv)
        next = level + 1;
    battery_values.level = next;
    /* Level 1 keeps the count, so it goes on if the voltage falls again. */
    if (level != 1)
        battery_values.low_windows = 0;
}

void battery_tick(void)
{
    /* The upper bits of a code are the level. The Switch commands add a bit for
     * the charger to it. */
    enum { CODE_STEP = 0x20, CODE_FULL = 0x80 };
    battery_values.sample_time += 2;
    /* The PMU presents a quarter of the battery voltage to the ADC. */
    battery_values.sum += 4 * adc_get_voltage(AD_CH_VBAT);
    if (++battery_values.samples >= WINDOW) {
        update_level(battery_values.sum);
        battery_values.sum = 0;
        battery_values.samples = 0;
    }
    uint8_t level = battery_values.level;
    battery_values.code = level < FULL ? level * CODE_STEP : CODE_FULL;
}

const BatteryState *battery_state(void)
{
    return &battery_values;
}

void battery_set_charge_status(ChargeStatus value)
{
    battery_values.charge_status = value;
}

void battery_set_level(uint8_t value)
{
    battery_values.level = value;
}

void battery_set_charge_level(uint8_t value)
{
    battery_values.charge_level = value;
}
