#ifndef SI_PROFILE_TRACK_H
#define SI_PROFILE_TRACK_H

#include "apps/gamepad/profile/mapping.h"

/* A track has 32 units for each step of a coordinate in the profile. */
enum {
    AXIS_SOURCE = 0xf0,
    MOTION_SOURCE = 0xf3,
    TRACK_SCALE = 32,
    TRACK_LAST = 8188,
    TRACK_CENTER = 4096,
    ANCHOR_DIVISOR = 4 /* The anchor has a quarter of the track's resolution. */
};

/* A stick at or beyond this level moves its contact without smoothing. */
enum { FULL_LEVEL = 115 };

/* Bits in the duration of the track of an axis. An exclusive one keeps the
 * stick from everything else it does. */
enum { AXIS_INVERTED = 1u << 0, AXIS_EXCLUSIVE = 1u << 1 };

/* What a gain in the profile is divided by. */
enum { GAIN_DIVISOR = 4, STICK_DIVISOR = 80, GYRO_DIVISOR = 48 };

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

unsigned track_available(Mapper *mapper);
void track_release(Mapper *mapper, uint8_t index);
uint8_t track_clamp(Mapper *mapper, unsigned index);
void track_load_step(Mapper *mapper, Mapping *mapping, uint8_t index, int8_t step);

#endif
