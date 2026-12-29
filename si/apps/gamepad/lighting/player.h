#ifndef SI_LIGHTING_PLAYER_H
#define SI_LIGHTING_PLAYER_H

#include "kernel/semaphore.h"
#include "apps/gamepad/lighting/animation.h"

typedef struct {
    uint8_t bank;
    uint8_t next_bank;
    uint8_t bank_pending;
    AnimationMode mode;
    AnimationPhase phase;
    uint16_t tick;
    Pattern pattern;
    Playback playback;
    LedColor leds[LED_COUNT];
    Semaphore led_ready;
} Player;

extern Player player;

#endif
