#include "input/reports.h"
#include "input/gamepad.h"
#include "reconstruction/ram.h"
#include <string.h>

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

static unsigned map_buttons(uint32_t buttons, const uint8_t *table, unsigned count)
{
    unsigned mapped = 0;
    for (unsigned i = 0; i < count; i++)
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
    XboxReport *report = &controller.report_work.xbox;
    report->id = 1;
    /* Both left axes and right Y are sampled before publishing left X.
     * Right X can still change while the left stick is being written. */
    const volatile uint16_t *axes = controller.axes;
    uint16_t left_x = axes[0], right_y = axes[3];
    uint16_t left_y = axes[1];
    put16(report->axes[0], left_x);
    put16(report->axes[1], ~left_y);
    put16(report->axes[2], axes[2]);
    put16(report->axes[3], ~right_y);
    put16(report->triggers[0], lt << 2);
    put16(report->triggers[1], rt << 2);
    report->hat = hat < 8 ? hat + 1 : 0;
    put16(report->buttons, map_buttons(buttons, xbox_buttons, sizeof xbox_buttons));
    memcpy(&controller.report_current.xbox, report, sizeof *report);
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
    put16(axes[1], sample.y == 0x8000 ? sample.y : ~sample.y);
}

void switch_update(uint32_t buttons, uint8_t hat)
{
    unsigned mapped = map_buttons(buttons, switch_buttons, sizeof switch_buttons);
    SwitchState *state = &controller.switch_input;
    state->right = mapped;
    state->shared = (mapped >> 8) | 0x80;
    state->left = mapped >> 16;
    StickSample left = switch_stick(&state->left_stick, controller.axes);
    StickSample right = switch_stick(&state->right_stick, controller.axes + 2);
    controller.switch_vibration[0] = 0;
    controller.switch_vibration[1] = 0;

    SimpleReport *report = &controller.report_simple.simple;
    mapped = map_buttons(buttons, simple_buttons, sizeof simple_buttons);
    report->buttons[0] = mapped;
    report->buttons[1] = (mapped >> 8) | ((buttons >> 12) & 0x30);
    report->hat = hat == 15 ? 8 : hat;
    simple_stick(report->axes, left);
    simple_stick(report->axes + 2, right);
}
