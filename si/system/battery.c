#include "system/battery.h"
#include "driver/adc_voltage.h"
#include "reconstruction/ram.h"

enum { WINDOW = 64, FULL = 4 };

static void update_level(uint32_t sum)
{
    uint16_t mv = sum / WINDOW;
    switch (controller.battery_level) {
        case 0:
            if (mv < 3450) {
                /* Publish every low window, including consecutive ones. */
                controller.battery_level = 0;
                controller.low_windows++;
                return;
            }
            controller.battery_level = mv > 3600;
            controller.low_windows = 0;
            return;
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
            if (mv < 4000)
                controller.battery_level = 3;
            else
                controller.battery_level = FULL;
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
        update_level(controller.battery_sum);
        controller.battery_sum = 0;
        controller.battery_samples = 0;
    }
    /* The serial interface and Switch commands share this encoding.
     * Switch adds the charge bit separately when framing the reply. */
    switch (controller.battery_level) {
        case 0:
            controller.battery_code = 0x00;
            break;
        case 1:
            controller.battery_code = 0x20;
            break;
        case 2:
            controller.battery_code = 0x40;
            break;
        case 3:
            controller.battery_code = 0x60;
            break;
        case FULL:
            controller.battery_code = 0x80;
            break;
        default:
            /* Out-of-range readings are reported as full. */
            controller.battery_code = 0x80;
            break;
    }
}
