#include "input/gamepad.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_input.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "switch/request.h"
#include "system/message.h"
#include "system/task_config.h"
#include "usb/hid.h"
#include <string.h>

enum {
    INPUT_CHANGED = 1u << 3,
    HOME_CONNECT = 1u << 16,
    ADDRESS_PENDING = 1u << 21,
    HOME_RELEASED = 1u << 23,
    PROFILE_BUTTON = 1u << 19,
    ADVERTISING_STOPPED = 1u << 16,
    HAT_NEUTRAL = 15
};

static void home_button(void)
{
    if (!(controller.buttons & (1u << PAD_HOME))) {
        if ((controller.flags & HOME_RELEASED) && controller.home_ticks >= 2 &&
            controller.home_ticks < 400 && (controller.disconnect_pending & 1) &&
            controller.mode == MODE_BLUETOOTH)
            hid_send_status(0);
        controller.flags |= HOME_RELEASED;
        controller.home_ticks = 0;
        return;
    }

    controller.home_ticks++;
    if ((controller.flags & VENDOR_SESSION) && (controller.flags & USB_HOST) &&
        !(controller.flags & HOME_CONNECT)) {
        controller.flags |= HOME_CONNECT;
        controller.pending_mode = PENDING_CONNECT;
        task_post(bt_main_name, BT_CONNECT, 0, NULL);
    }
    if (controller.disconnect_pending && controller.mode == MODE_BLUETOOTH) {
        if (controller.home_ticks == 2)
            hid_send_status(1);
        else if (controller.home_ticks == 10)
            hid_send_status(0);
    }
    if (controller.home_ticks > 10000)
        controller.home_ticks = 10000;
}

/* The shared gamepad loop includes a local profile gesture. The normal
 * Main button translation on this board never sets PROFILE_BUTTON. */
static void profile_gesture(void)
{
    if (!(controller.buttons & PROFILE_BUTTON)) {
        controller.gesture_latch = 0;
        controller.gesture_changed = 0;
        return;
    }
    unsigned y = controller.stick_bytes[1];
    if (controller.gesture_latch) {
        if (y >= 113 && y <= 143)
            controller.gesture_latch = 0;
        return;
    }
    if (y >= 64 && y <= 192)
        return;
    controller.gesture_latch = 1;
    unsigned level = controller.rumble.profile;
    if (y < 64) {
        if (!level)
            return;
        if (level == RUMBLE_LOW)
            level = 0;
        else if (level == RUMBLE_MEDIUM)
            level = RUMBLE_LOW;
        else if (level == RUMBLE_DEFAULT)
            level = RUMBLE_MEDIUM;
        else
            level = RUMBLE_DEFAULT;
    } else {
        if (!level)
            level = RUMBLE_LOW;
        else if (level == RUMBLE_LOW)
            level = RUMBLE_MEDIUM;
        else
            level = RUMBLE_DEFAULT;
    }
    if (level != controller.rumble.profile)
        controller.gesture_changed = 1;
    controller.rumble.profile = level;
    rumble_override(level);
}

static void feedback(void)
{
    if (!controller.hid_ready && !(controller.flags & USB_HOST)) {
        controller.motors[MOTOR_LEFT] = controller.motors[MOTOR_RIGHT] = 0;
        return;
    }
    profile_gesture();
    rumble_tick();
}

static void activity(void)
{
    controller.service_time = 0;
    controller.flags |= INPUT_CHANGED;
}

static void input_changes(void)
{
    if (controller.buttons != controller.previous_buttons) {
        controller.previous_buttons = controller.buttons;
        activity();
    }
    if (memcmp(controller.previous_sticks, controller.stick_bytes, STICK_AXES)) {
        if (controller.stick_changed) {
            controller.stick_changed = 0;
            memcpy(controller.previous_sticks, controller.stick_bytes, STICK_AXES);
            activity();
        } else {
            controller.stick_changed = 1;
        }
    }
    if (controller.lt != controller.previous_lt) {
        controller.previous_lt = controller.lt;
        activity();
    }
    if (controller.rt != controller.previous_rt) {
        controller.previous_rt = controller.rt;
        activity();
    }
}

static uint8_t direction(uint32_t buttons)
{
    unsigned pad = (buttons >> PAD_LEFT) & 15;
    switch (pad) {
        case 8:
            return 0;
        case 12:
            return 1;
        case 4:
            return 2;
        case 6:
            return 3;
        case 2:
            return 4;
        case 3:
            return 5;
        case 1:
            return 6;
        case 9:
            return 7;
        default:
            return HAT_NEUTRAL;
    }
}

static void switch_service(void)
{
    switch_update();
    if (controller.disconnect_pending)
        switch_requests();
    if (controller.hid_ready_mask) {
        hid_process();
    } else if (controller.flags & USB_HOST) {
        if (controller.flags & ADDRESS_PENDING) {
            controller.flags &= ~ADDRESS_PENDING;
            hid_send_address();
            controller.report_interval = 1;
        }
        if (controller.usb_phase >= 3) {
            controller.switch_usb = 1;
            switch_send_standard();
        }
    }
    if (controller.disconnect_pending && controller.switch_mode == SWITCH_EXTENDED &&
        !(controller.report_flags & ADVERTISING_STOPPED)) {
        controller.report_flags |= ADVERTISING_STOPPED;
        hci_command(&hci_commands[LE_SET_ADV_ENABLE], 0);
        controller.reconnect = 0;
    }
}

void gamepad_service(void)
{
    if (controller.mode == MODE_XINPUT && (controller.flags & USB_HOST)) {
        /* The wired path takes nine snapshots before polling the buttons. */
        for (unsigned i = 0; i < 9; i++) {
            uint16_t previous[STICK_AXES];
            memcpy(previous, controller.axes, sizeof previous);
            stick_update();
            xinput_update();
        }
    }
    gamepad_sample();
    home_button();
    stick_update();
    feedback();
    input_changes();
    controller.hat = direction(controller.buttons);

    switch (controller.mode) {
        case MODE_XINPUT:
            hid_process();
            xinput_update();
            if (controller.flags & USB_HOST)
                usb_send_report(controller.report_work.bytes, sizeof(XInputReport));
            break;
        case MODE_SWITCH:
            switch_service();
            break;
        case MODE_BLUETOOTH:
            xbox_update();
            break;
        case MODE_FLASHPLAY:
            flashplay_frame();
            break;
    }
}
