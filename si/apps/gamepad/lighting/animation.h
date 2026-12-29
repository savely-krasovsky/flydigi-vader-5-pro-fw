#ifndef SI_ANIMATION_H
#define SI_ANIMATION_H

#include "apps/gamepad/lighting/patterns.h"
#include <stdbool.h>

typedef enum { ANIMATION_LOOP, ANIMATION_ONCE } AnimationMode;
typedef enum { PLAYING, FINISHING, WAITING_FOR_BANK } AnimationPhase;

typedef struct {
    uint8_t current, last;
    uint16_t interval;
    uint8_t brightness, flags;
} Playback;

_Static_assert(sizeof(Playback) == 6 && offsetof(Playback, interval) == 2, "animation clock");
_Static_assert(offsetof(Playback, brightness) == 4, "animation scale");

/* The display and player validate the byte stored in the active bank. */
static inline bool animation_bank_valid(uint8_t bank)
{
    return bank < BANK_COUNT;
}

void animation_load_header(void);
void animation_select(AnimationBank bank, AnimationMode mode);
void animation_loop(AnimationBank bank);

unsigned animation_bank(void);

#endif
