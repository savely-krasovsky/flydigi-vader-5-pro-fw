#include "input/reports.h"
#include "input/gamepad.h"
#include "reconstruction/ram.h"
#include "usb/endpoint.h"
#include <stdbool.h>
#include <string.h>

enum { REPORT_CHANGED = 1u << 15 };

static const uint8_t xinput_buttons[] = {
    [PAD_Y] = 14,  [PAD_B] = 12,  [PAD_A] = 13,     [PAD_X] = 15,    [PAD_LB] = 8, [PAD_RB] = 9,
    [PAD_LT] = 16, [PAD_RT] = 17, [PAD_SELECT] = 5, [PAD_START] = 4, [PAD_LS] = 6, [PAD_RS] = 7};

/* Clockwise from up. Higher hat values represent the neutral position. */
static const uint32_t xinput_dpad[] = {1, 9, 8, 10, 2, 6, 4, 5};

/* Invert the sign bit to convert offset binary to signed little-endian. */
static inline unsigned signed_axis_high(unsigned axis)
{
    return (axis >> 8) ^ 0x80;
}

void xinput_update(void)
{
    uint32_t buttons = controller.buttons;
    unsigned mapped = 0;
    for (unsigned i = 0; i < sizeof xinput_buttons; i++)
        if (buttons & (1u << i))
            mapped |= 1u << xinput_buttons[i];

    int hat = (int8_t)controller.hat;
    unsigned dpad = (unsigned)hat > 7 ? 0 : xinput_dpad[hat];

    /* Sample the shared axes from right Y down to left X before the
     * first report store. Each trigger is read when its byte is due. */
    const volatile uint16_t *axes = controller.axes;
    uint16_t right_y = axes[3];
    uint16_t right_x = axes[2];
    uint16_t left_y = axes[1];
    uint16_t left_x = axes[0];

    XInputReport *report = &controller.report_work.xinput;
    report->id = 0;
    report->size = sizeof *report;
    report->buttons[0] = mapped | dpad;
    report->buttons[1] = mapped >> 8;
    if (buttons & (1u << PAD_HOME))
        report->buttons[1] |= 4;
    if (buttons & (1u << PAD_MENU))
        report->buttons[1] |= 8;
    report->left_trigger = controller.lt;
    report->right_trigger = controller.rt;

    report->axes[0][0] = left_x;
    report->axes[0][1] = signed_axis_high(left_x);
    report->axes[1][0] = left_y;
    report->axes[1][1] = signed_axis_high(left_y);
    report->axes[2][0] = right_x;
    report->axes[2][1] = signed_axis_high(right_x);
    report->axes[3][0] = right_y;
    report->axes[3][1] = signed_axis_high(right_y);

    for (uint8_t *p = report->reserved; p < report->reserved + sizeof report->reserved; ++p)
        *p = 0;

    XInputReport *current = &controller.report_current.xinput;
    XInputReport *previous = &controller.report_previous.xinput;
    memcpy(current, report, sizeof *current);
    controller.report_flags &= ~REPORT_CHANGED;
    /* The flag is shared with the report consumers. Acknowledging one
     * difference does not prevent a later byte from publishing another. */
    for (unsigned i = 0; i < sizeof *current; ++i) {
        if (controller.report_previous.bytes[i] != controller.report_current.bytes[i])
            controller.report_flags |= REPORT_CHANGED;
    }
    bool unchanged = !(controller.report_flags & REPORT_CHANGED);
    if (unchanged)
        return;

    memcpy(previous, current, sizeof *previous);
    usb_send_report((const uint8_t *)current, sizeof *current);
}
