#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/input/gamepad.h"
#include "apps/gamepad/input/pad_input.h"
#include "apps/gamepad/input/pad_reports.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/usb/hid.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

PadReports pad_reports;

/* Bits of the second button byte. */
enum { XINPUT_GUIDE = 1u << 2, XINPUT_SHARE = 1u << 3 };

/* A bit of report_flags(). */
enum { REPORT_CHANGED = 1u << 15 };

static const uint8_t xinput_buttons[] = {
    [PAD_Y] = 14,  [PAD_B] = 12,  [PAD_A] = 13,     [PAD_X] = 15,    [PAD_LB] = 8, [PAD_RB] = 9,
    [PAD_LT] = 16, [PAD_RT] = 17, [PAD_SELECT] = 5, [PAD_START] = 4, [PAD_LS] = 6, [PAD_RS] = 7};

/* Clockwise from up. Higher hat values represent the neutral position. */
static const uint32_t xinput_dpad[HAT_POINTS] = {1, 9, 8, 10, 2, 6, 4, 5};

/* Invert the sign bit to convert offset binary to signed little-endian. */
static unsigned signed_axis_high(unsigned axis)
{
    return (axis >> 8) ^ 0x80;
}

void xinput_update(void)
{
    uint32_t buttons = pad_input.buttons;
    unsigned mapped = 0;
    for (unsigned i = 0; i < sizeof xinput_buttons; i++)
        if (buttons & (1u << i))
            mapped |= 1u << xinput_buttons[i];

    uint8_t hat = pad_input.hat;
    unsigned dpad = hat < HAT_POINTS ? xinput_dpad[hat] : 0;

    /* Sample the shared axes from right Y down to left X before the
     * first report store. Each trigger is read when its byte is due. */
    const uint16_t *axes = pad_input.axes;
    uint16_t right_y = axes[3];
    uint16_t right_x = axes[2];
    uint16_t left_y = axes[1];
    uint16_t left_x = axes[0];

    XInputReport *report = &pad_reports.work.xinput;
    report->id = 0;
    report->size = sizeof *report;
    report->buttons[0] = mapped | dpad;
    report->buttons[1] = mapped >> 8;
    if (buttons & (1u << PAD_HOME))
        report->buttons[1] |= XINPUT_GUIDE;
    if (buttons & (1u << PAD_MENU))
        report->buttons[1] |= XINPUT_SHARE;
    report->left_trigger = pad_input.lt;
    report->right_trigger = pad_input.rt;

    report->axes[0][0] = left_x;
    report->axes[0][1] = signed_axis_high(left_x);
    report->axes[1][0] = left_y;
    report->axes[1][1] = signed_axis_high(left_y);
    report->axes[2][0] = right_x;
    report->axes[2][1] = signed_axis_high(right_x);
    report->axes[3][0] = right_y;
    report->axes[3][1] = signed_axis_high(right_y);

    /* Keep the six reserved bytes in the same byte stream as the axes.
     * A regular memset calls the ROM. */
    __builtin_memset(report->reserved, 0, sizeof report->reserved);

    XInputReport *current = &pad_reports.current.xinput;
    XInputReport *previous = &pad_reports.previous.xinput;
    memcpy(current, report, sizeof *current);
    report_flags_clear(REPORT_CHANGED);
    /* The flag is shared with the report consumers. Acknowledging one
     * difference does not prevent a later byte from publishing another. */
    for (unsigned i = 0; i < sizeof *current; ++i) {
        if (pad_reports.previous.bytes[i] != pad_reports.current.bytes[i])
            report_flags_set(REPORT_CHANGED);
    }
    bool unchanged = !report_flags_test(REPORT_CHANGED);
    if (unchanged)
        return;

    memcpy(previous, current, sizeof *previous);
    usb_send_report((const uint8_t *)current, sizeof *current);
}

const PadReports *gamepad_reports(void)
{
    return &pad_reports;
}

GamepadReport *gamepad_work_report(void)
{
    return &pad_reports.work;
}

const uint8_t xbox_buttons[] = {[PAD_Y] = 3,      [PAD_B] = 1,     [PAD_A] = 0,   [PAD_X] = 2,
                                [PAD_LB] = 4,     [PAD_RB] = 5,    [PAD_LT] = 16, [PAD_RT] = 17,
                                [PAD_SELECT] = 6, [PAD_START] = 7, [PAD_LS] = 8,  [PAD_RS] = 9};

const uint8_t simple_buttons[] = {[PAD_Y] = 3,      [PAD_B] = 1,     [PAD_A] = 0,   [PAD_X] = 2,
                                  [PAD_LB] = 4,     [PAD_RB] = 5,    [PAD_LT] = 6,  [PAD_RT] = 7,
                                  [PAD_SELECT] = 8, [PAD_START] = 9, [PAD_LS] = 10, [PAD_RS] = 11};

const uint8_t switch_buttons[] = {
    [PAD_Y] = 0,   [PAD_B] = 2,     [PAD_A] = 3,     [PAD_X] = 1,      [PAD_LB] = 22,
    [PAD_RB] = 6,  [PAD_LT] = 23,   [PAD_RT] = 7,    [PAD_SELECT] = 8, [PAD_START] = 9,
    [PAD_LS] = 11, [PAD_RS] = 10,   [PAD_LEFT] = 19, [PAD_DOWN] = 16,  [PAD_RIGHT] = 18,
    [PAD_UP] = 17, [PAD_HOME] = 12, [PAD_MENU] = 13};

_Static_assert(sizeof xbox_buttons == 12 && sizeof simple_buttons == 12 &&
                   sizeof switch_buttons == 18,
               "Report button map sizes");
