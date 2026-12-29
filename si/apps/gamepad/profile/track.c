#include "apps/gamepad/profile/track.h"
#include "apps/gamepad/profile/mapping.h"
#include <stdbool.h>

unsigned track_available(Mapper *mapper)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &mapper->tracks[i];
        if ((int8_t)track->type < 0 && !track->released)
            return i;
    }
    return TRACK_COUNT;
}

void track_release(Mapper *mapper, uint8_t index)
{
    if (index >= TRACK_COUNT)
        return;
    /* Publish the pending release last. An inactive contact first loses
     * its type and then its input source before it enters that state. */
    volatile MotionTrack *track = &mapper->tracks[index];
    track->active = 0;
    track->type = UNBOUND;
    track->source = UNBOUND;
    track->released = 1;
}

uint8_t track_clamp(Mapper *mapper, unsigned index)
{
    MotionTrack *track = &mapper->tracks[index];
    bool clipped = false;
    if ((int16_t)track->x <= 0) {
        track->x = 0;
        clipped = true;
    } else if ((int16_t)track->x >= TRACK_LAST) {
        track->x = TRACK_LAST;
        clipped = true;
    }
    if ((int16_t)track->y <= 0) {
        track->y = 0;
        clipped = true;
    } else if ((int16_t)track->y >= TRACK_LAST) {
        track->y = TRACK_LAST;
        clipped = true;
    }
    return clipped;
}

void track_load_step(Mapper *mapper, Mapping *mapping, uint8_t index, int8_t step)
{
    if ((uint8_t)step >= STEP_COUNT) {
        track_release(mapper, index);
        return;
    }
    const MotionStep *entry = &mapping->steps[step];
    MotionTrack *track = &mapper->tracks[index];
    track->step = entry->type;
    track->x = entry->x * TRACK_SCALE;
    track->y = entry->y * TRACK_SCALE;
    track->target_x = track->x;
    track->target_y = track->y;
    track->scale_x = entry->dx;
    track->scale_y = entry->dy;
    track->start_delay = entry->delay;
    track->remaining = entry->duration;
    track->next = entry->next;
    track->active = 0;
    /* Clear both activation bytes in one store before resetting the
     * age. A contact reader can observe the state between those writes. */
    volatile MotionTrack *control = track;
    control->timing.activation = 0;
    control->timing.ticks = 0;

    int32_t dx = 0;
    int32_t dy = 0;
    if (entry->type == STEP_DRAG && entry->duration) {
        dx = entry->dx * TRACK_SCALE / entry->duration;
        dy = entry->dy * TRACK_SCALE / entry->duration;
    }
    track->dx = (int16_t)dx;
    track->dy = (int16_t)dy;
}
