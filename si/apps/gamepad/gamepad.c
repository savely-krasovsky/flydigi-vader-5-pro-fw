#include "apps/gamepad/gamepad.h"
#include "apps/gamepad/bt/report.h"
#include "apps/gamepad/task_state.h"
#include "base/state.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/hci.h"
#include "apps/gamepad/feedback/rumble.h"
#include "apps/gamepad/input/gamepad.h"
#include "apps/gamepad/input/hid_reports.h"
#include "apps/gamepad/input/reports.h"
#include "kernel/message.h"
#include "apps/gamepad/profile/frame.h"
#include "apps/gamepad/profile/report.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "apps/gamepad/state/cable.h"
#include "system/connection.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/lighting/indicator.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/settings/settings.h"
#include "usb/endpoint.h"
#include "apps/gamepad/usb/hid.h"
#include "usb/receive.h"
#include <stddef.h>

MODULE_STATE struct {
    uint32_t buttons;
    uint32_t sticks;
    uint8_t lt;
    uint8_t rt;
    uint8_t stick_changed;
    uint16_t home_ticks;
} gamepad_previous;

/* Bits of link_flags(). */
enum {
    INPUT_CHANGED = 1u << 3,
    HOME_CONNECT = 1u << 16,
    ADDRESS_PENDING = 1u << 21,
    HOME_RELEASED = 1u << 23
};
/* A bit of report_flags(). */
enum { ADVERTISING_STOPPED = 1u << 16 };

/* How long Home is held. The Xbox host sees a press from the second tick to
 * the tenth, or to the release. */
enum {
    HOME_DOWN_TICKS = 2,
    HOME_UP_TICKS = 10,
    HOME_HOLD_FIRST = 251,
    HOME_HOLD_LAST = 499,
    HOME_CLICK_LIMIT = 400,
    HOME_TICKS_MAX = 10000
};
enum { HOME_UP, HOME_DOWN };

enum { XINPUT_REFRESHES = 9 };

/* The output reports of a wired host. */
enum {
    XINPUT_RUMBLE_REPORT = 0,
    XINPUT_RUMBLE_SIZE = 8,
    HID_LIGHTS_REPORT = 1,
    HID_RUMBLE_REPORT = 2
};

typedef union {
    struct {
        uint8_t id, size, reserved, left, right;
    } xinput;
    struct {
        uint8_t id, reserved, mask;
    } lights;
    struct {
        uint8_t id, reserved, right, left;
    } rumble;
} WiredOutput;

_Static_assert(offsetof(WiredOutput, xinput.right) == 4 && offsetof(WiredOutput, rumble.left) == 3,
               "wired output reports");

static void home_released(void)
{
    if (link_flags_test(HOME_RELEASED) && gamepad_previous.home_ticks >= HOME_DOWN_TICKS &&
        gamepad_previous.home_ticks < HOME_CLICK_LIMIT &&
        (connection_state()->disconnect_pending & 1) && mode_state()->mode == MODE_BLUETOOTH)
        hid_send_status(HOME_UP);
    link_flags_set(HOME_RELEASED);
    gamepad_previous.home_ticks = 0;
}

static void home_button(void)
{
    if (!(gamepad_state()->buttons & (1u << PAD_HOME))) {
        home_released();
        return;
    }

    /* The USB interrupt can change the link flags between these tests. */
    gamepad_previous.home_ticks++;
    if (link_flags_test(VENDOR_SESSION) && link_flags_test(USB_HOST) &&
        !link_flags_test(HOME_CONNECT)) {
        link_flags_set(HOME_CONNECT);
        mode_state_set_pending(PENDING_CONNECT);
        task_post(bt_main_name, BT_CONNECT, 0, NULL);
    }
    if (gamepad_previous.home_ticks == HOME_DOWN_TICKS) {
        if (connection_state()->disconnect_pending && mode_state()->mode == MODE_BLUETOOTH)
            hid_send_status(HOME_DOWN);
    } else if (gamepad_previous.home_ticks == HOME_UP_TICKS) {
        if (connection_state()->disconnect_pending && mode_state()->mode == MODE_BLUETOOTH)
            hid_send_status(HOME_UP);
    } else if (gamepad_previous.home_ticks >= HOME_HOLD_FIRST &&
               gamepad_previous.home_ticks <= HOME_HOLD_LAST) {
        /* This window exits before the clamp of a long hold. */
        return;
    } else if (gamepad_previous.home_ticks > HOME_TICKS_MAX) {
        gamepad_previous.home_ticks = HOME_TICKS_MAX;
    }
}

typedef struct {
    uint32_t buttons;
    uint8_t lt, rt;
} PadControls;

static PadControls input_changes(void)
{
    PadControls sample;
    sample.buttons = gamepad_state()->buttons;
    if (sample.buttons != gamepad_previous.buttons) {
        task_state.service_time = 0;
        gamepad_previous.buttons = sample.buttons;
        link_flags_set(INPUT_CHANGED);
    }
    /* Take one unaligned snapshot. A second change accepts all four
     * axes together, including the values that did not move. */
    const uint8_t *axes = gamepad_state()->stick_bytes;
    uint32_t sticks =
        axes[0] | ((uint32_t)axes[1] << 8) | ((uint32_t)axes[2] << 16) | ((uint32_t)axes[3] << 24);
    if (sticks != gamepad_previous.sticks) {
        if (gamepad_previous.stick_changed) {
            task_state.service_time = 0;
            gamepad_previous.sticks = sticks;
            link_flags_set(INPUT_CHANGED);
            gamepad_previous.stick_changed = 0;
        } else {
            gamepad_previous.stick_changed = 1;
        }
    }
    sample.lt = gamepad_state()->lt;
    if (sample.lt != gamepad_previous.lt) {
        task_state.service_time = 0;
        gamepad_previous.lt = sample.lt;
        link_flags_set(INPUT_CHANGED);
    }
    sample.rt = gamepad_state()->rt;
    if (sample.rt != gamepad_previous.rt) {
        task_state.service_time = 0;
        gamepad_previous.rt = sample.rt;
        link_flags_set(INPUT_CHANGED);
    }
    return sample;
}

static uint8_t direction(uint32_t buttons)
{
    /* The shared hat byte holds the directional switches in clockwise
     * order before the conversion to an eight-way report value. */
    enum { UP = 1, RIGHT = 2, DOWN = 4, LEFT = 8 };
    unsigned pad = 0;
    if (buttons & (1u << PAD_UP))
        pad |= UP;
    if (buttons & (1u << PAD_RIGHT))
        pad |= RIGHT;
    if (buttons & (1u << PAD_DOWN))
        pad |= DOWN;
    if (buttons & (1u << PAD_LEFT))
        pad |= LEFT;
    gamepad_set_hat(pad);
    switch (pad) {
        case RIGHT:
            return 2;
        case DOWN | RIGHT:
            return 3;
        case DOWN:
            return 4;
        case DOWN | LEFT:
            return 5;
        case LEFT:
            return 6;
        case UP | LEFT:
            return 7;
        case UP:
            return 0;
        case UP | RIGHT:
            return 1;
        default:
            return HAT_NEUTRAL;
    }
}

static void switch_service(uint32_t buttons, uint8_t hat)
{
    switch_update(buttons, hat);
    if (connection_state()->disconnect_pending)
        switch_requests();
    if (hid_report_pending()) {
        hid_process();
    } else if (link_flags_test(USB_HOST)) {
        if (link_flags_test(ADDRESS_PENDING)) {
            link_flags_clear(ADDRESS_PENDING);
            hid_send_address();
            report_set_interval(1);
        }
        if (cable_state()->phase >= CABLE_CONFIRMED) {
            switch_set_usb(1);
            switch_send_standard();
        }
    }
    if (connection_state()->disconnect_pending && switch_state()->report_id == SWITCH_EXTENDED &&
        !report_flags_test(ADVERTISING_STOPPED)) {
        report_flags_set(ADVERTISING_STOPPED);
        hci_command(&hci_commands[LE_SET_ADV_ENABLE], 0);
        connection_set_reconnect(0);
    }
}

void gamepad_service(void)
{
    if (mode_state()->mode == MODE_XINPUT && link_flags_test(USB_HOST)) {
        /* The wired path takes nine snapshots before polling the buttons. */
        for (unsigned i = 0; i < XINPUT_REFRESHES; i++) {
            stick_update();
            xinput_update();
        }
    }
    gamepad_sample();
    home_button();
    stick_update();
    gamepad_feedback();
    /* Use the same controls for activity detection and both HID formats.
     * The next Main sample can arrive during hat conversion. */
    PadControls sample = input_changes();
    uint8_t hat = direction(sample.buttons);
    gamepad_set_hat(hat);

    unsigned mode = mode_state()->mode;
    if (mode == MODE_XINPUT) {
        hid_process();
        xinput_update();
        if (link_flags_test(USB_HOST))
            usb_send_report(gamepad_work_report()->bytes, sizeof(XInputReport));
        return;
    }
    if (mode == MODE_SWITCH) {
        switch_service(sample.buttons, hat);
        return;
    }
    if (mode == MODE_BLUETOOTH) {
        xbox_update(sample.buttons, hat, sample.lt, sample.rt);
        return;
    }
    if (mode == MODE_FLASHPLAY) {
        FlashplayInput input;
        flashplay_frame(&input);
    }
}

MODULE_STATE uint8_t hid_output_report[USB_PACKET_SIZE];

void hid_process(void)
{
    uint8_t *report = hid_output_report;
    if (!hid_take_report(report))
        return;

    const WiredOutput *output = (const WiredOutput *)report;
    switch (mode_state()->mode) {
        case MODE_XINPUT:
            if (output->xinput.id == XINPUT_RUMBLE_REPORT &&
                output->xinput.size == XINPUT_RUMBLE_SIZE)
                rumble_update(output->xinput.left, output->xinput.right);
            break;
        case MODE_HID:
            if (output->lights.id == HID_LIGHTS_REPORT) {
                indicator_set_profile_mask(output->lights.mask);
                link_flags_set(PEER_LINKED);
            } else if (output->rumble.id == HID_RUMBLE_REPORT) {
                rumble_update(output->rumble.left, output->rumble.right);
            }
            break;
        default:
            switch_usb_output(report);
            break;
    }
}
