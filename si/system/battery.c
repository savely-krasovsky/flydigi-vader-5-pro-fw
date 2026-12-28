#include "system/battery.h"
#include "driver/adc_voltage.h"
#include "driver/charger.h"

static BatteryState battery_values;

enum { WINDOW = 64, FULL = 4 };

static void update_level(uint32_t sum)
{
    uint16_t mv = sum / WINDOW;
    switch (battery_values.level) {
        case 0:
            if (mv < 3450) {
                /* Publish every low window, including consecutive ones. */
                battery_values.level = 0;
                battery_values.low_windows++;
                return;
            }
            battery_values.level = mv > 3600;
            battery_values.low_windows = 0;
            return;
        case 1:
            battery_values.level = mv < 3500 ? 0 : mv > 3700 ? 2 : 1;
            return;
        case 2:
            battery_values.level = mv < 3600 ? 1 : mv > 3900 ? 3 : 2;
            break;
        case 3:
            battery_values.level = mv < 3800 ? 2 : mv > 4100 ? 4 : 3;
            break;
        case FULL:
            if (mv < 4000)
                battery_values.level = 3;
            else
                battery_values.level = FULL;
            break;
        default:
            battery_values.level = FULL;
            return;
    }
    battery_values.low_windows = 0;
}

void battery_tick(void)
{
    battery_values.sample_time += 2;
    battery_values.sum += adc_battery_mv();
    if (++battery_values.samples >= WINDOW) {
        update_level(battery_values.sum);
        battery_values.sum = 0;
        battery_values.samples = 0;
    }
    /* The serial interface and Switch commands share this encoding.
     * Switch adds the charge bit separately when framing the reply. */
    switch (battery_values.level) {
        case 0:
            battery_values.code = 0x00;
            break;
        case 1:
            battery_values.code = 0x20;
            break;
        case 2:
            battery_values.code = 0x40;
            break;
        case 3:
            battery_values.code = 0x60;
            break;
        case FULL:
            battery_values.code = 0x80;
            break;
        default:
            /* Out-of-range readings are reported as full. */
            battery_values.code = 0x80;
            break;
    }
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
