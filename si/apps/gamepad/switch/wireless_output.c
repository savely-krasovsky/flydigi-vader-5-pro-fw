#include "apps/gamepad/switch/wireless_output.h"
#include "apps/gamepad/link/board.h"
#include "apps/gamepad/switch/request.h"
#include "apps/gamepad/switch/rumble.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/subcommand.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"

enum { HID_DATA_OUT = 0xa2 };

/* A HID report of the host without the H4 packet type. */
typedef struct {
    uint8_t acl[SWITCH_ACL_HEADER], l2cap[4], transaction;
} HidOutputHeader;

/* Xbox output report 3. The motors are in percent. */
typedef struct {
    HidOutputHeader header;
    uint8_t id, enable, triggers[2], left, right;
} XboxRumble;

enum { XBOX_RUMBLE_REPORT = 3, XBOX_MOTOR_MAX = 100, XBOX_RUMBLE_TICKS = 30 };

_Static_assert(sizeof(HidOutputHeader) == SWITCH_ACL_PREFIX && offsetof(XboxRumble, left) == 13 &&
                   offsetof(XboxRumble, right) == 14,
               "HID output reports");

static uint8_t motor_level(uint8_t percent)
{
    return (uint8_t)(percent * 255 / XBOX_MOTOR_MAX);
}

/* The dispatcher has already sampled the left level into the request. */
static void xbox_output(const uint8_t *packet, ClassicRequest request)
{
    const XboxRumble *report = (const XboxRumble *)packet;
    if (request.identifier != XBOX_RUMBLE_REPORT || (rumble_overridden() & 1))
        return;
    rumble_set_motor(MOTOR_LEFT, motor_level(request.argument[1]));
    rumble_set_motor(MOTOR_RIGHT, motor_level(report->right));
    uint8_t left = rumble_motor(MOTOR_LEFT);
    uint8_t right = rumble_motor(MOTOR_RIGHT);
    board_set_motors(left, right);
    rumble_update(left, right);
    if (report->left)
        rumble_set_timeout(MOTOR_LEFT, XBOX_RUMBLE_TICKS);
    if (report->right)
        rumble_set_timeout(MOTOR_RIGHT, XBOX_RUMBLE_TICKS);
}

void hid_wireless_output(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                         const uint8_t *packet, ClassicRequest request)
{
    policy_set_wireless_ready(1);
    if (((const HidOutputHeader *)packet)->transaction != HID_DATA_OUT)
        return;
    if (mode_state()->mode == MODE_BLUETOOTH) {
        xbox_output(packet, request);
        return;
    }
    switch (request.identifier) {
        case SWITCH_COMMAND:
            session->subcommand = packet[SWITCH_ACL_PREFIX + offsetof(SwitchOutput, command)];
            session->usb = 0;
            if (connection_state()->hid_ready)
                switch_subcommand(session, wireless_level, usb_level, packet);
            break;
        case SWITCH_VIBRATION: {
            uint8_t *report = (uint8_t *)&session->rumble;
            for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
                report[i] = packet[SWITCH_ACL_PREFIX + i];
            switch_rumble_apply(session, wireless_level, usb_level);
            break;
        }
        case SWITCH_MCU_REQUEST: {
            /* The low byte of the ACL size is enough for these requests. */
            uint8_t size = (uint8_t)(packet[2] + SWITCH_ACL_HEADER);
            session->mcu_length = size;
            for (unsigned i = 0; i < size; ++i)
                session->mcu_mailbox[i] = packet[i];
            report_flags_set(MCU_PENDING);
            break;
        }
        default:
            break;
    }
}
