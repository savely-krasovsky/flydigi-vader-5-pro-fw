#include "input/hid_reports.h"
#include "base/state.h"
#include "input/pad_input.h"
#include "input/pad_reports.h"
#include "input/reports.h"
#include <string.h>

MODULE_STATE uint8_t switch_vibration[2];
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
    uint8_t mapped_hat;
    switch (hat) {
        case 0:
            mapped_hat = 1;
            break;
        case 1:
            mapped_hat = 2;
            break;
        case 2:
            mapped_hat = 3;
            break;
        case 3:
            mapped_hat = 4;
            break;
        case 4:
            mapped_hat = 5;
            break;
        case 5:
            mapped_hat = 6;
            break;
        case 6:
            mapped_hat = 7;
            break;
        case 7:
            mapped_hat = 8;
            break;
        default:
            mapped_hat = 0;
            break;
    }
    XboxReport *report = &pad_reports.work.xbox;
    report->id = 1;
    /* Both left axes and right Y are sampled before publishing left X.
     * Right X can still change while the left stick is being written. */
    const volatile uint16_t *axes = pad_input.axes;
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
    state->shared = (mapped >> 8) | 0x80;
    state->left = mapped >> 16;
    StickSample left = switch_stick(&state->left_stick, pad_input.axes);
    StickSample right = switch_stick(&state->right_stick, pad_input.axes + 2);
    switch_vibration[0] = 0;
    switch_vibration[1] = 0;
    SimpleReport *report = &pad_reports.simple.simple;
    mapped = map_buttons(buttons, simple_buttons, sizeof simple_buttons);
    report->buttons[0] = mapped;
    unsigned high = (mapped >> 8) | ((buttons >> 12) & 0x10);
    report->buttons[1] = high | ((buttons >> 12) & 0x20);
    report->hat = hat == 15 ? 8 : hat;
    simple_stick(report->axes, left);
    simple_stick(report->axes + 2, right);
}
