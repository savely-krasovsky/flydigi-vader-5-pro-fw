#include "input/reports.h"
#include "input/gamepad.h"
#include "reconstruction/ram.h"
#include "usb/endpoint.h"
#include <string.h>

enum { REPORT_CHANGED = 1u << 15 };

static const uint8_t xinput_buttons[] = {
    [PAD_Y] = 14,  [PAD_B] = 12,  [PAD_A] = 13,     [PAD_X] = 15,    [PAD_LB] = 8, [PAD_RB] = 9,
    [PAD_LT] = 16, [PAD_RT] = 17, [PAD_SELECT] = 5, [PAD_START] = 4, [PAD_LS] = 6, [PAD_RS] = 7};

/* Clockwise from up. Higher hat values represent the neutral position. */
static const uint32_t xinput_dpad[] = {1, 9, 8, 10, 2, 6, 4, 5};

void xinput_update(void)
{
    uint32_t buttons = controller.buttons;
    unsigned mapped = 0;
    for (unsigned i = 0; i < sizeof xinput_buttons; i++)
        if (buttons & (1u << i))
            mapped |= 1u << xinput_buttons[i];
    unsigned hat = controller.hat;
    if (hat < 8)
        mapped |= xinput_dpad[hat];

    XInputReport *report = &controller.report_work.xinput;
    report->id = 0;
    report->size = sizeof *report;
    report->buttons = mapped | ((buttons >> 6) & 0x0c00);
    report->left_trigger = controller.lt;
    report->right_trigger = controller.rt;
    for (unsigned i = 0; i < STICK_AXES; i++)
        report->axes[i] = controller.axes[i] - 0x8000;
    memset(report->reserved, 0, sizeof report->reserved);

    XInputReport *current = &controller.report_current.xinput;
    XInputReport *previous = &controller.report_previous.xinput;
    memcpy(current, report, sizeof *current);
    controller.report_flags &= ~REPORT_CHANGED;
    /* The flag is shared with the report consumers. Acknowledging one
     * difference does not prevent a later byte from publishing another. */
    for (unsigned i = 0; i < sizeof *current; ++i) {
        if (controller.report_current.bytes[i] != controller.report_previous.bytes[i])
            controller.report_flags |= REPORT_CHANGED;
    }
    if (controller.report_flags & REPORT_CHANGED) {
        memcpy(previous, current, sizeof *previous);
        usb_send_report((const uint8_t *)current, sizeof *current);
    }
}
