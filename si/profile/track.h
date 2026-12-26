#ifndef SI_PROFILE_TRACK_H
#define SI_PROFILE_TRACK_H

#include "profile/mapping.h"

enum { AXIS_SOURCE = 0xf0, MOTION_SOURCE = 0xf3, TRACK_SCALE = 32 };

static inline void track_advance(MotionTrack *track)
{
    if (track->ticks < UINT8_MAX)
        track->ticks++;
}

void track_sequence(unsigned index);
unsigned track_available(void);
void track_release(unsigned index);
bool track_clamp(unsigned index);
void track_load_step(unsigned index, unsigned step);
void track_start_button(unsigned binding, uint8_t delay);
unsigned track_start_motion(unsigned binding, uint8_t delay);
void track_start_axis(uint8_t source);

void track_follow(unsigned index, unsigned axis);
void track_ease(unsigned index, unsigned axis);
void track_trigger(unsigned index, unsigned invert, unsigned axis);

#endif
