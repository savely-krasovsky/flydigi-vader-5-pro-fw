#include "driver/board_power.h"
#include "reconstruction/catalog.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "driver/wakeup.h"
#include "usb/device.h"

void board_power_setup(void)
{
    power.enter = board_sleep_enter;
    power.exit = board_sleep_exit;
    power.power_off = board_power_off;
    power.off_mode = 0;
    records_load_settings();
    if (controller.wake_variant == WAKE_ALTERNATE)
        wake_configure(&catalog.wake_profiles[0]);
    else
        wake_configure(&catalog.wake_profiles[1]);
    if ((p33_read(P3_PINR_CON) & 1) && p33_read(P3_PORT_SEL10) == 58)
        p33_update(P3_PINR_CON, 2, 1, 0);
}

void board_disconnect_usb(void)
{
    usb_disable();
}
