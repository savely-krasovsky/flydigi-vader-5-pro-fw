#ifndef SI_GAMEPAD_REPORTS_H
#define SI_GAMEPAD_REPORTS_H

#include "input/stick.h"
#include <stddef.h>

typedef struct {
    uint8_t id, size;
    uint16_t buttons;
    uint8_t left_trigger, right_trigger;
    int16_t axes[STICK_AXES];
    uint8_t reserved[6];
} XInputReport;

typedef struct {
    uint8_t id, buttons[2], hat;
    uint16_t axes[STICK_AXES];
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

_Static_assert(sizeof(XInputReport) == 20 && offsetof(XInputReport, axes) == 6, "XInput");
_Static_assert(sizeof(SimpleReport) == 12 && offsetof(SimpleReport, axes) == 4, "Switch simple");
_Static_assert(sizeof(XboxReport) == 16 && offsetof(XboxReport, hat) == 13, "Xbox Bluetooth");

void xinput_update(void);
void xbox_update(void);
void switch_update(void);

#endif
