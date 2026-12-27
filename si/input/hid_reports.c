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
    for (unsigned i = 0; i < STICK_AXES; i++) {
        uint16_t axis = controller.axes[i];
        put16(report->axes[i], i & 1 ? ~axis : axis);
    }
    put16(report->triggers[0], lt << 2);
    put16(report->triggers[1], rt << 2);
    report->hat = hat < 8 ? hat + 1 : 0;
    put16(report->buttons, map_buttons(buttons, xbox_buttons, sizeof xbox_buttons));
    memcpy(&controller.report_current.xbox, report, sizeof *report);
}

static StickPair switch_stick(uint16_t x, uint16_t y)
{
    return (StickPair){x >> 4, (x >> 12) | (y & 0xf0), y >> 8};
}

void switch_update(uint32_t buttons, uint8_t hat)
{
    unsigned mapped = map_buttons(buttons, switch_buttons, sizeof switch_buttons);
    SwitchState *state = &controller.switch_input;
    state->right = mapped;
    state->shared = (mapped >> 8) | 0x80;
    state->left = mapped >> 16;
    state->left_stick = switch_stick(controller.axes[0], controller.axes[1]);
    state->right_stick = switch_stick(controller.axes[2], controller.axes[3]);
    controller.switch_vibration[0] = controller.switch_vibration[1] = 0;

    SimpleReport *report = &controller.report_simple.simple;
    mapped = map_buttons(buttons, simple_buttons, sizeof simple_buttons);
    report->buttons[0] = mapped;
    report->buttons[1] = (mapped >> 8) | ((buttons >> 12) & 0x30);
    report->hat = hat == 15 ? 8 : hat;
    for (unsigned i = 0; i < STICK_AXES; i++) {
        uint16_t axis = controller.axes[i];
        report->axes[i] = (i & 1) && axis != 0x8000 ? ~axis : axis;
    }
}
