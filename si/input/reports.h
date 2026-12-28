#ifndef SI_GAMEPAD_REPORTS_H
#define SI_GAMEPAD_REPORTS_H

#include "input/stick.h"
#include <stddef.h>

typedef struct {
    uint8_t id, size;
    uint8_t buttons[2];
    uint8_t left_trigger, right_trigger;
    uint8_t axes[STICK_AXES][2];
    uint8_t reserved[6];
} XInputReport;

typedef struct {
    uint8_t id, buttons[2], hat;
    uint8_t axes[STICK_AXES][2];
} SimpleReport;

typedef struct {
    uint8_t id, axes[STICK_AXES][2], triggers[2][2], hat, buttons[2];
} XboxReport;

typedef union {
    XInputReport xinput;
    SimpleReport simple;
    XboxReport xbox;
    uint8_t bytes[64];
} GamepadReport;

/* The buttons and sticks of a Switch input report. */
typedef struct {
    uint8_t right, shared, left;
    StickPair left_stick, right_stick;
} SwitchState;

_Static_assert(sizeof(XInputReport) == 20 && offsetof(XInputReport, id) == 0 &&
                   offsetof(XInputReport, size) == 1 && offsetof(XInputReport, buttons) == 2 &&
                   offsetof(XInputReport, left_trigger) == 4 &&
                   offsetof(XInputReport, right_trigger) == 5 &&
                   offsetof(XInputReport, axes) == 6 && offsetof(XInputReport, reserved) == 14,
               "XInput");
_Static_assert(sizeof(SimpleReport) == 12 && offsetof(SimpleReport, axes) == 4, "Switch simple");
_Static_assert(sizeof(XboxReport) == 16 && offsetof(XboxReport, hat) == 13, "Xbox Bluetooth");

_Static_assert(sizeof(SwitchState) == 9 && offsetof(SwitchState, left_stick) == 3, "Switch state");

typedef struct {
    GamepadReport previous;
    GamepadReport simple;
    GamepadReport current;
    GamepadReport work;
    SwitchState switch_input;
} PadReports;

const PadReports *gamepad_reports(void);

void xinput_update(void);
void xbox_update(uint32_t buttons, uint8_t hat, uint8_t lt, uint8_t rt);
void switch_update(uint32_t buttons, uint8_t hat);

extern const uint8_t xbox_buttons[12];
extern const uint8_t simple_buttons[12];
extern const uint8_t switch_buttons[18];

/* The buffer in which a report is put together before it is sent. The Switch
 * handlers build their replies in it too. */
GamepadReport *gamepad_work_report(void);

#endif
