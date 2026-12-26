#include "link/dongle.h"
#include "bluetooth/channels.h"
#include "bluetooth/host.h"
#include "bluetooth/controller_task.h"
#include "bluetooth/le_config.h"
#include "bluetooth/radio_config.h"
#include "driver/board_io.h"
#include "driver/clock.h"
#include "driver/gpio.h"
#include "driver/p33.h"
#include "driver/random.h"
#include "input/gamepad.h"
#include "link/user.h"
#include "reconstruction/ram.h"
#include "storage/profiles.h"
#include "storage/user_config.h"
#include "switch/calibration.h"
#include "system/apps.h"
#include "system/task_config.h"
#include <string.h>

/* Remaining task entries in the partial link. */
void usb_device_dispatch(SystemEvent *event, void *context);
void bluetooth_task(void);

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
    controller.report_interval = 1;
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

static int dongle_random(uint8_t *output, uint8_t length)
{
    random_fill_words(output, length);
    return 1;
}

static void start_mapping(void)
{
    controller.validate = mapping_validate;
    controller.random_bytes = dongle_random;
    mapping_validate(&mapping);
    memset(&controller.mapping, 0, sizeof controller.mapping);
    memset(controller.tracks, 0, sizeof controller.tracks);
    controller.mapping.motion_enabled = 1;
    mapping_index();
    controller.mapping_mode = 0;
    memset(controller.mapping_override, UNBOUND, sizeof controller.mapping_override);
}

int dongle_transition(Application *app, AppState state, const Intent *intent)
{
    enum { START_SERVICE = 0x400001 };
    (void)app;
    if (state != APP_START || !intent || intent->action != ACTION_DONGLE)
        return 0;

    clock_set("sys", 96000000);
    radio_set_clock(clock_rate("sys"));
    p33_or(P3_ANA_CON2, 8);
    board_io_start();
    dongle_identify();
    dongle_restore();
    task_delay(1);

    event_register(2, usb_device_dispatch);
    controller.usb_port = 0;
    controller_launch();
    while (!controller_wait_ready())
        task_delay(2);

    bus_start();
    start_mapping();
    gamepad_sample();
    task_launch(user_task, user_name);
    task_post(user_name, START_SERVICE, 0, NULL);
    task_launch(host_task, stack_name);
    task_launch(bluetooth_task, bt_main_name);
    task_post(bt_main_name, START_SERVICE, 0, NULL);
    return 0;
}
