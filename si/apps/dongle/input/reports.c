#include "input/reports.h"
#include "base/state.h"
#include "input/gamepad.h"
#include "state/flags.h"
#include "usb/app_hid.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

MODULE_STATE PadReports pad_reports;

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
    const PadInput *input = gamepad_state();
    uint32_t buttons = input->buttons;
    unsigned mapped = 0;
    for (unsigned i = 0; i < sizeof xinput_buttons; i++)
        if (buttons & (1u << i))
            mapped |= 1u << xinput_buttons[i];

    uint8_t hat = input->hat;
    unsigned dpad = hat < HAT_POINTS ? xinput_dpad[hat] : 0;

    /* Sample the shared axes from right Y down to left X before the
     * first report store. Each trigger is read when its byte is due. */
    const uint16_t *axes = stick_axes();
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
    report->left_trigger = input->lt;
    report->right_trigger = input->rt;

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

static const uint8_t xbox_buttons[] = {
    [PAD_Y] = 3,   [PAD_B] = 1,   [PAD_A] = 0,      [PAD_X] = 2,     [PAD_LB] = 4, [PAD_RB] = 5,
    [PAD_LT] = 16, [PAD_RT] = 17, [PAD_SELECT] = 6, [PAD_START] = 7, [PAD_LS] = 8, [PAD_RS] = 9};

static const uint8_t simple_buttons[] = {
    [PAD_Y] = 3,  [PAD_B] = 1,  [PAD_A] = 0,      [PAD_X] = 2,     [PAD_LB] = 4,  [PAD_RB] = 5,
    [PAD_LT] = 6, [PAD_RT] = 7, [PAD_SELECT] = 8, [PAD_START] = 9, [PAD_LS] = 10, [PAD_RS] = 11};

static const uint8_t switch_buttons[] = {
    [PAD_Y] = 0,   [PAD_B] = 2,     [PAD_A] = 3,     [PAD_X] = 1,      [PAD_LB] = 22,
    [PAD_RB] = 6,  [PAD_LT] = 23,   [PAD_RT] = 7,    [PAD_SELECT] = 8, [PAD_START] = 9,
    [PAD_LS] = 11, [PAD_RS] = 10,   [PAD_LEFT] = 19, [PAD_DOWN] = 16,  [PAD_RIGHT] = 18,
    [PAD_UP] = 17, [PAD_HOME] = 12, [PAD_MENU] = 13};

_Static_assert(sizeof xbox_buttons == 12 && sizeof simple_buttons == 12 &&
                   sizeof switch_buttons == 18,
               "Report button map sizes");

enum { XBOX_INPUT_REPORT = 1 };
/* The neutral position in the simple Switch report. */
enum { SIMPLE_HAT_NEUTRAL = 8 };
/* SwitchState.shared: always set. */
enum { SWITCH_SHARED_SET = 0x80 };
/* Bits of the second button byte of the simple report. */
enum { SIMPLE_HOME = 0x10, SIMPLE_CAPTURE = 0x20 };

static unsigned map_buttons(uint32_t buttons, const uint8_t *table, unsigned count)
{
    unsigned i = 0, mapped = 0;
    for (; i < count; i++)
        if (buttons & (1u << i))
            mapped |= 1u << table[i];
    return mapped;
}

static void put16(uint8_t bytes[2], uint16_t value)
{
    bytes[0] = value;
    bytes[1] = value >> 8;
}

void xbox_update(uint32_t buttons, uint8_t hat, uint8_t lt, uint8_t rt)
{
    unsigned mapped = map_buttons(buttons, xbox_buttons, sizeof xbox_buttons);
    /* Zero is the neutral position here, and up is 1. */
    uint8_t mapped_hat = hat < HAT_POINTS ? hat + 1 : 0;
    XboxReport *report = &pad_reports.work.xbox;
    report->id = XBOX_INPUT_REPORT;
    /* Both left axes and right Y are sampled before publishing left X.
     * Right X can still change while the left stick is being written. */
    const volatile uint16_t *axes = stick_axes();
    uint16_t left_x = axes[0], right_y = axes[3];
    uint16_t left_y = axes[1];
    put16(report->axes[0], left_x);
    put16(report->axes[1], ~left_y);
    put16(report->axes[2], axes[2]);
    put16(report->axes[3], ~right_y);
    put16(report->triggers[0], lt << 2);
    put16(report->triggers[1], rt << 2);
    report->hat = mapped_hat;
    put16(report->buttons, mapped);
    memcpy(&pad_reports.current.xbox, report, sizeof *report);
}

typedef struct {
    uint16_t x, y;
} StickSample;

/* The low byte reaches the standard report before the Y sample arrives.
 * Retain both full coordinates for the simple report. */
static StickSample switch_stick(StickPair *pair, const uint16_t *axes)
{
    uint16_t x = axes[0];
    pair->low = x >> 4;
    uint16_t y = axes[1];
    pair->shared = (x >> 12) | (y & 0xf0);
    pair->high = y >> 8;
    return (StickSample){x, y};
}

static void simple_stick(uint8_t axes[][2], StickSample sample)
{
    put16(axes[0], sample.x);
    put16(axes[1], sample.y == 0x8000 ? 0x8000 : ~sample.y);
}

void switch_update(uint32_t buttons, uint8_t hat)
{
    /* The simple report puts Home and Menu above the mapped buttons.
     * Its neutral direction follows the eight compass points. */
    unsigned mapped = map_buttons(buttons, switch_buttons, sizeof switch_buttons);
    SwitchState *state = &pad_reports.switch_input;
    state->right = mapped;
    state->shared = (mapped >> 8) | SWITCH_SHARED_SET;
    state->left = mapped >> 16;
    const uint16_t *axes = stick_axes();
    StickSample left = switch_stick(&state->left_stick, axes);
    StickSample right = switch_stick(&state->right_stick, axes + 2);
    SimpleReport *report = &pad_reports.simple.simple;
    mapped = map_buttons(buttons, simple_buttons, sizeof simple_buttons);
    report->buttons[0] = mapped;
    unsigned high = (mapped >> 8) | ((buttons >> 12) & SIMPLE_HOME);
    report->buttons[1] = high | ((buttons >> 12) & SIMPLE_CAPTURE);
    report->hat = hat == HAT_NEUTRAL ? SIMPLE_HAT_NEUTRAL : hat;
    simple_stick(report->axes, left);
    simple_stick(report->axes + 2, right);
}
