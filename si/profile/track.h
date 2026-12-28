#ifndef SI_PROFILE_TRACK_H
#define SI_PROFILE_TRACK_H

#include "profile/mapping.h"

enum { AXIS_SOURCE = 0xf0, MOTION_SOURCE = 0xf3, TRACK_SCALE = 32 };

/* Analog contacts that a button can reuse without lifting the finger.
 * Pass a sampled type or a field with no side effects. */
#define TRACK_REPLACEABLE(kind)                                                                    \
    ((kind) == MAP_EASE || (kind) == MAP_LEFT_AXIS || (kind) == MAP_RIGHT_AXIS ||                  \
     (kind) == MAP_AXIS_SWITCH || (kind) == MAP_THRESHOLD || (kind) == MAP_LOCK_AXIS)

/* Keep the age in the caller so the duration check and increment use one sample. */
static inline void track_advance(MotionTrack *track)
{
    if (track->ticks < UINT8_MAX)
        track->ticks++;
}

unsigned track_available(void);
void track_release(uint8_t index);
uint8_t track_clamp(unsigned index);
void track_load_step(uint8_t index, int8_t step);

#endif
