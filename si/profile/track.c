#include "profile/track.h"
#include "reconstruction/ram.h"
#include <stdbool.h>

unsigned track_available(void)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if ((int8_t)track->type < 0 && !track->released)
            return i;
    }
    return TRACK_COUNT;
}

void track_release(unsigned index)
{
    if (index >= TRACK_COUNT)
        return;
    MotionTrack *track = &controller.tracks[index];
    track->active = 0;
    track->type = UNBOUND;
    track->source = UNBOUND;
    track->released = 1;
}

void track_load_step(unsigned index, unsigned step)
{
    if ((uint8_t)step >= STEP_COUNT) {
        track_release(index);
        return;
    }
    MotionTrack *track = &controller.tracks[index];
    const MotionStep *entry = &mapping.steps[step];
    track->step = entry->type;
    track->x = track->target_x = entry->x * TRACK_SCALE;
    track->y = track->target_y = entry->y * TRACK_SCALE;
    track->scale_x = entry->dx;
    track->scale_y = entry->dy;
    track->start_delay = entry->delay;
    track->remaining = entry->duration;
    track->next = entry->next;
    track->active = 0;
    track->ticks = 0;
    track->delay = 0;
    track->engaged = 0;
    track->dx = track->dy = 0;
    if (entry->type == STEP_DRAG) {
        track->dx = entry->dx * TRACK_SCALE / entry->duration;
        track->dy = entry->dy * TRACK_SCALE / entry->duration;
    }
}

bool track_clamp(unsigned index)
{
    enum { LAST = 8188 };
    MotionTrack *track = &controller.tracks[index];
    bool clipped = false;
    if ((int16_t)track->x <= 0) {
        track->x = 0;
        clipped = true;
    } else if ((int16_t)track->x >= LAST) {
        track->x = LAST;
        clipped = true;
    }
    if ((int16_t)track->y <= 0) {
        track->y = 0;
        clipped = true;
    } else if ((int16_t)track->y >= LAST) {
        track->y = LAST;
        clipped = true;
    }
    return clipped;
}
