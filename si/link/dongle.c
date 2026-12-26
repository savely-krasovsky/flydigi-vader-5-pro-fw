#include "link/dongle.h"
#include "bluetooth/channels.h"
#include "bluetooth/le_config.h"
#include "driver/gpio.h"
#include "input/gamepad.h"
#include "reconstruction/ram.h"
#include "storage/profiles.h"
#include "storage/user_config.h"
#include "switch/calibration.h"
#include <string.h>

static const ProductInfo product_info = {{0x14, 0x1a, 0x03, 0x19}, "18F500-P-A", 2};
static const AdvertisedName advertised_name = {20, 9, "Flydigi Vader 5 Pro"};

static void usb_input(unsigned pin)
{
    gpio_pullup(pin, false);
    gpio_pulldown(pin, false);
    gpio_input(pin);
    gpio_digital(pin, true);
}

void dongle_identify(void)
{
    memcpy(controller.board_address, bluetooth_settings.address, sizeof controller.board_address);
    memcpy(controller.local_address, controller.board_address, sizeof controller.local_address);
    controller.product = product_info;
    controller.name_size = sizeof advertised_name;
    controller.advertisement = advertised_name;

    /* Each octet wraps independently. */
    memcpy(controller.le_address, controller.local_address, sizeof controller.le_address);
    controller.le_address[4] += 34;
    controller.le_address[5] += 34;
    le_set_public_address();
    usb_input(USB_DP);
    usb_input(USB_DM);
}

static void defaults(void)
{
    controller.flags = 0;
    controller.report_flags = 0;
    controller.mode = MODE_SWITCH;
    controller.host_ready = 0;
    controller.mode_delay = 0;
    controller.peer_state = 0;
    controller.wake_delay = 0;
    controller.reconnect = 0;
    controller.report_enabled = 1;
    controller.buttons = 0;
    controller.usb_suspended = 0;
    controller.alternate_peer = 0;
    controller.connect_delay = 0;
    controller.mode_hold = 0;
    controller.profile_dirty = 0;
    controller.connection_handle = 0;
    controller.charge_status = 0;
    controller.saved_options[0] = 0;
    controller.battery_level = 160;
    controller.profile_mask = 15;
    controller.indicator_mode = 0;
    controller.link_pending = 0;
    controller.link_state = 0;
    controller.usb_phase = 0;
    controller.report_mode = 0;
    controller.startup_option = 4;
    startup_slot = 0;
    controller.indicator_period = 25;
    controller.service_requested = 1;
    controller.report_pending = 0;
    controller.report_delay = 0;
    controller.host_enabled = 1;
    for (unsigned i = 0; i < MOTOR_COUNT; i++) {
        controller.rumble.kick[i] = 0;
        controller.rumble.timeout[i] = 0;
        controller.rumble.request[i] = 0;
        controller.motor[i].active = 0;
    }
    controller.rumble_override = 0;
    controller.rumble.profile = RUMBLE_DEFAULT;
}

void dongle_restore(void)
{
    gamepad_sample();
    profiles_load_peers();
    controller.mode_flags = controller.buttons;
    switch_load_calibration();
    defaults();
    profiles_restore();
    channels_reset();
}
