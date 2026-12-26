#ifndef SI_PATTERNS_H
#define SI_PATTERNS_H

#include <stddef.h>
#include <stdint.h>

enum { LED_COUNT = 10, FRAME_COUNT = 10, PATTERN_FORMAT = 3 };

typedef enum {
    PROFILE,
    STARTUP,
    BLUETOOTH_PAIR,
    BLUETOOTH_SEARCH,
    SWITCH_PAIR,
    SWITCH_SEARCH,
    FLASHPLAY_PAIR,
    FLASHPLAY_SEARCH,
    CALIBRATION,
    BATTERY_WARNING,
    CHARGE_LOW,
    CHARGE_MEDIUM,
    CHARGE_HIGH,
    CHARGED,
    OTHER_SEARCH,
    WHITE_CHASE,
    COLOR_CYCLE,
    BANK_OFF,
    DRAGON_BALL_STARTUP,
    DRAGON_BALL_CHARGED,
    ELYSIA_STARTUP,
    ELYSIA_CHARGED,
    BANK_COUNT
} AnimationBank;

typedef struct {
    uint8_t red, green, blue;
} Color;

typedef struct {
    uint8_t green, red, blue;
} LedColor;

/* Main sends one complete pattern with command 31. Bytes 2 and 3,
 * reserved in Main's decoder, are read by the SI playback code. */
typedef struct {
    uint8_t reserved, format, flags, first;
    uint8_t last, interval, brightness, led_count;
    uint8_t gradient, reserved9;
    uint8_t mask[LED_COUNT];
    Color frames[FRAME_COUNT][LED_COUNT];
} Pattern;

_Static_assert(sizeof(Color) == 3 && offsetof(Color, green) == 1, "RGB");
_Static_assert(sizeof(LedColor) == 3 && offsetof(LedColor, red) == 1, "GRB");
_Static_assert(sizeof(Pattern) == 320 && offsetof(Pattern, first) == 3, "animation");
_Static_assert(offsetof(Pattern, interval) == 5 && offsetof(Pattern, mask) == 10,
               "animation header");
_Static_assert(offsetof(Pattern, frames) == 20, "animation frames");

/* PROFILE is writable. The other banks keep their power-on patterns. */
extern Pattern patterns[BANK_COUNT];
void patterns_upload(const uint8_t *data, uint16_t size);

#endif
