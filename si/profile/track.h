#ifndef SI_PROFILE_TRACK_H
#define SI_PROFILE_TRACK_H

#include "profile/mapping.h"

enum { AXIS_SOURCE = 0xf0, MOTION_SOURCE = 0xf3, TRACK_SCALE = 32 };

static inline void track_advance(MotionTrack *track)
{
    if (track->ticks < UINT8_MAX)
        track->ticks++;
}

void track_sequence(unsigned index, unsigned type);
unsigned track_available(void);
void track_release(uint8_t index);
bool track_clamp(unsigned index);
void track_load_step(uint8_t index, int8_t step);
void track_start_button(uint8_t binding, uint8_t delay);
uint8_t track_start_motion(uint8_t binding, uint8_t delay);
void track_start_axis(uint8_t source);

void track_follow(uint8_t index, unsigned axis);
void track_ease(uint8_t index, unsigned axis);
void track_trigger(uint8_t index, unsigned invert, uint8_t axis);

#endif
