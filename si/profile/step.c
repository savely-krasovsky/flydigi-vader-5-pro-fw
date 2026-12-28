#include "profile/track.h"
#include "profile/mapping.h"
#include "reconstruction/ram.h"

void track_load_step(uint8_t index, int8_t step)
{
    if ((uint8_t)step >= STEP_COUNT) {
        track_release(index);
        return;
    }
    const MotionStep *entry = &mapping.steps[step];
    MotionTrack *track = &controller.tracks[index];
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
    track->dx = dx;
    track->dy = dy;
}
