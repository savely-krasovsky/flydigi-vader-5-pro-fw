#ifndef SI_ANIMATION_H
#define SI_ANIMATION_H

#include "lighting/patterns.h"

typedef enum { ANIMATION_LOOP, ANIMATION_ONCE } AnimationMode;
typedef enum { PLAYING, FINISHING, WAITING_FOR_BANK } AnimationPhase;

typedef struct {
    uint8_t current, last;
    uint16_t interval;
    uint8_t brightness, flags;
} Playback;

_Static_assert(sizeof(Playback) == 6 && offsetof(Playback, interval) == 2, "animation clock");
_Static_assert(offsetof(Playback, brightness) == 4, "animation scale");

void animation_load_header(void);
void animation_select(AnimationBank bank, AnimationMode mode);
void animation_loop(AnimationBank bank);
void animation_upload(const uint8_t *data, uint16_t size);

#endif
