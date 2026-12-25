#ifndef SI_ANIMATION_H
#define SI_ANIMATION_H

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
    BANK_OFF = 17,
    DRAGON_BALL_STARTUP,
    DRAGON_BALL_CHARGED,
    ELYSIA_STARTUP,
    ELYSIA_CHARGED,
    BANK_COUNT
} AnimationBank;

typedef enum { ANIMATION_LOOP, ANIMATION_ONCE } AnimationMode;
void animation_select(AnimationBank bank, AnimationMode mode);
void animation_loop(AnimationBank bank);

#endif
