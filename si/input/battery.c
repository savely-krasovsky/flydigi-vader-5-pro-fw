#include "input/battery.h"
#include "driver/adc_voltage.h"
#include "reconstruction/ram.h"

enum { WINDOW = 64, FULL = 4 };

static void update_level(uint16_t mv)
{
    switch (controller.battery_level) {
        case 0:
            if (mv < 3450) {
                /* Publish every low window, including consecutive ones. */
                controller.battery_level = 0;
                controller.low_windows++;
                return;
            }
            controller.battery_level = mv > 3600;
            break;
        case 1:
            controller.battery_level = mv < 3500 ? 0 : mv > 3700 ? 2 : 1;
            return;
        case 2:
            controller.battery_level = mv < 3600 ? 1 : mv > 3900 ? 3 : 2;
            break;
        case 3:
            controller.battery_level = mv < 3800 ? 2 : mv > 4100 ? 4 : 3;
            break;
        case FULL:
            controller.battery_level = mv >= 4000 ? 4 : 3;
            break;
        default:
            controller.battery_level = FULL;
            return;
    }
    controller.low_windows = 0;
}

void battery_tick(void)
{
    controller.sample_time += 2;
    controller.battery_sum += adc_battery_mv();
    if (++controller.battery_samples >= WINDOW) {
        update_level(controller.battery_sum / WINDOW);
        controller.battery_sum = 0;
        controller.battery_samples = 0;
    }
    unsigned level = controller.battery_level;
    controller.battery_code = (level > FULL ? FULL : level) << 5;
}
