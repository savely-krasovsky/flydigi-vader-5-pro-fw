#include "control/gamepad.h"
#include "base/state.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_input.h"
#include "control/task_state.h"
#include "feedback/rumble.h"
#include "input/gamepad.h"
#include "input/hid_reports.h"
#include "input/reports.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "profile/frame.h"
#include "profile/report.h"
#include "switch/report.h"
#include "switch/request.h"
#include "switch/session.h"
#include "switch/usb_output.h"
#include "system/bluetooth_events.h"
#include "system/cable.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/indicator.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/settings.h"
#include "usb/receive.h"
#include <string.h>

MODULE_STATE struct {
    uint32_t buttons;
    uint32_t sticks;
    uint8_t lt;
    uint8_t rt;
    uint8_t stick_changed;
    uint16_t home_ticks;
} gamepad_previous;

enum {
    INPUT_CHANGED = 1u << 3,
    HOME_CONNECT = 1u << 16,
    ADDRESS_PENDING = 1u << 21,
    HOME_RELEASED = 1u << 23,
    ADVERTISING_STOPPED = 1u << 16,
    HAT_NEUTRAL = 15
};

/* Connection flags may change in the USB IRQ between button tests. */

static void home_button(void)
{
    if (!(gamepad_state()->buttons & (1u << PAD_HOME))) {
        if (link_flags_test(HOME_RELEASED) && gamepad_previous.home_ticks >= 2) {
            if (gamepad_previous.home_ticks < 400 && (connection_state()->disconnect_pending & 1) &&
                mode_state()->mode == MODE_BLUETOOTH)
                hid_send_status(0);
        }
        link_flags_set(HOME_RELEASED);
        gamepad_previous.home_ticks = 0;
        return;
    }

    gamepad_previous.home_ticks++;
    if (link_flags_test(VENDOR_SESSION) && link_flags_test(USB_HOST) &&
        !link_flags_test(HOME_CONNECT)) {
        link_flags_set(HOME_CONNECT);
        mode_state_set_pending(PENDING_CONNECT);
        task_post(bt_main_name, BT_CONNECT, 0, NULL);
    }
    if (gamepad_previous.home_ticks == 2) {
        if (connection_state()->disconnect_pending && mode_state()->mode == MODE_BLUETOOTH)
            hid_send_status(1);
    } else if (gamepad_previous.home_ticks == 10) {
        if (connection_state()->disconnect_pending && mode_state()->mode == MODE_BLUETOOTH)
            hid_send_status(0);
    } else if ((uint16_t)(gamepad_previous.home_ticks - 251) < 249) {
        /* The 251..499 tick window exits before the long-hold clamp. */
        return;
    } else if (gamepad_previous.home_ticks > 10000) {
        gamepad_previous.home_ticks = 10000;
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
            pacing_set_interval(1);
        }
        if (cable_state()->phase >= 3) {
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
        for (unsigned i = 0; i < 9; i++) {
            uint16_t previous[STICK_AXES];
            memcpy(previous, gamepad_state()->axes, sizeof previous);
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

    switch (mode_state()->mode) {
        case MODE_XINPUT:
            if (report[0] == 0 && report[1] == 8)
                rumble_update(report[3], report[4]);
            break;
        case MODE_HID:
            if (report[0] == 1) {
                indicator_set_profile_mask(report[2]);
                link_flags_set(PEER_LINKED);
            } else if (report[0] == 2) {
                rumble_update(report[3], report[2]);
            }
            break;
        default:
            switch_usb_output(report);
            break;
    }
}
