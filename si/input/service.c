#include "input/gamepad.h"
#include "reconstruction/catalog.h"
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

/* Connection flags may change in the USB IRQ between button tests. */
static volatile uint32_t *const link_flags = &controller.flags;

static void home_button(void)
{
    if (!(controller.buttons & (1u << PAD_HOME))) {
        if ((*link_flags & HOME_RELEASED) && controller.home_ticks >= 2 &&
            controller.home_ticks < 400 && (controller.disconnect_pending & 1) &&
            controller.mode == MODE_BLUETOOTH)
            hid_send_status(0);
        *link_flags |= HOME_RELEASED;
        controller.home_ticks = 0;
        return;
    }

    controller.home_ticks++;
    if ((*link_flags & VENDOR_SESSION) && (*link_flags & USB_HOST) &&
        !(*link_flags & HOME_CONNECT)) {
        *link_flags |= HOME_CONNECT;
        controller.pending_mode = PENDING_CONNECT;
        task_post(catalog.bt_main_name, BT_CONNECT, 0, NULL);
    }
    if (controller.home_ticks == 2) {
        if (controller.disconnect_pending && controller.mode == MODE_BLUETOOTH)
            hid_send_status(1);
    } else if (controller.home_ticks == 10) {
        if (controller.disconnect_pending && controller.mode == MODE_BLUETOOTH)
            hid_send_status(0);
    } else if (controller.home_ticks > 10000) {
        controller.home_ticks = 10000;
    }
}

/* The shared gamepad loop includes a local profile gesture. The normal
 * Main button translation on this board never sets PROFILE_BUTTON. */
static void profile_gesture(void)
{
    if (!(controller.buttons & PROFILE_BUTTON)) {
        controller.gesture_latch = 0;
        if (controller.gesture_changed)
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
    /* The Bluetooth serial task can update this byte too. A request
     * to reduce rumble at the lower limit still writes zero. */
    volatile uint8_t *profile = &controller.rumble.profile;
    unsigned previous = *profile;
    unsigned level = previous;
    if (y < 64) {
        if (!level) {
            *profile = 0;
            return;
        }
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
    *profile = level;
    if (level != previous)
        controller.gesture_changed = 1;
    rumble_override(level);
}

static void feedback(void)
{
    if (!controller.hid_ready && !(*link_flags & USB_HOST)) {
        controller.motors[MOTOR_LEFT] = 0;
        controller.motors[MOTOR_RIGHT] = 0;
        return;
    }
    profile_gesture();
    rumble_tick();
}

typedef struct {
    uint32_t buttons;
    uint8_t lt, rt;
} PadControls;

static PadControls input_changes(void)
{
    PadControls sample;
    sample.buttons = controller.buttons;
    if (sample.buttons != controller.previous_buttons) {
        controller.service_time = 0;
        controller.previous_buttons = sample.buttons;
        *link_flags |= INPUT_CHANGED;
    }
    /* Take one unaligned snapshot. A second change accepts all four
     * axes together, including the values that did not move. */
    const uint8_t *axes = controller.stick_bytes;
    uint32_t sticks =
        axes[0] | ((uint32_t)axes[1] << 8) | ((uint32_t)axes[2] << 16) | ((uint32_t)axes[3] << 24);
    if (sticks != controller.previous_sticks) {
        if (controller.stick_changed) {
            controller.service_time = 0;
            controller.previous_sticks = sticks;
            *link_flags |= INPUT_CHANGED;
            controller.stick_changed = 0;
        } else {
            controller.stick_changed = 1;
        }
    }
    sample.lt = controller.lt;
    if (sample.lt != controller.previous_lt) {
        controller.service_time = 0;
        controller.previous_lt = sample.lt;
        *link_flags |= INPUT_CHANGED;
    }
    sample.rt = controller.rt;
    if (sample.rt != controller.previous_rt) {
        controller.service_time = 0;
        controller.previous_rt = sample.rt;
        *link_flags |= INPUT_CHANGED;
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
    volatile uint8_t *hat = &controller.hat;
    *hat = pad;
    switch (pad) {
        case UP:
            return 0;
        case UP | RIGHT:
            return 1;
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
        default:
            return HAT_NEUTRAL;
    }
}

static void switch_service(uint32_t buttons, uint8_t hat)
{
    switch_update(buttons, hat);
    if (controller.disconnect_pending)
        switch_requests();
    if (controller.hid_ready_mask) {
        hid_process();
    } else if (*link_flags & USB_HOST) {
        if (*link_flags & ADDRESS_PENDING) {
            *link_flags &= ~ADDRESS_PENDING;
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
        hci_command(&catalog.hci_commands[LE_SET_ADV_ENABLE], 0);
        controller.reconnect = 0;
    }
}

void gamepad_service(void)
{
    if (controller.mode == MODE_XINPUT && (*link_flags & USB_HOST)) {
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
    /* Use the same controls for activity detection and both HID formats.
     * The next Main sample can arrive during hat conversion. */
    PadControls sample = input_changes();
    uint8_t hat = direction(sample.buttons);
    controller.hat = hat;

    switch (controller.mode) {
        case MODE_XINPUT:
            hid_process();
            xinput_update();
            if (*link_flags & USB_HOST)
                usb_send_report(controller.report_work.bytes, sizeof(XInputReport));
            break;
        case MODE_SWITCH:
            switch_service(sample.buttons, hat);
            break;
        case MODE_BLUETOOTH:
            xbox_update(sample.buttons, hat, sample.lt, sample.rt);
            break;
        case MODE_FLASHPLAY: {
            FlashplayInput input;
            flashplay_frame(&input);
            break;
        }
    }
}
