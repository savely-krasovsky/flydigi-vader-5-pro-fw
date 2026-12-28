#include "profile/track.h"
#include "reconstruction/startup.h"
#include "system/arithmetic.h"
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

/* The invalid-step path uses a short branch to the same contact release
 * entry as button and analog input. */
#pragma code_seg(".text.profile.step")
void track_release(uint8_t index)
{
    if (index >= TRACK_COUNT)
        return;
    /* Publish the pending release last. An inactive contact first loses
     * its type and then its input source before it enters that state. */
    volatile MotionTrack *track = &controller.tracks[index];
    track->active = 0;
    track->type = UNBOUND;
    track->source = UNBOUND;
    track->released = 1;
}

void track_load_step(uint8_t index, int8_t step)
{
    if ((uint8_t)step >= STEP_COUNT) {
        track_release(index);
        return;
    }
    const MotionStep *entry = &startup.mapping.steps[step];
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

    /* SI uses r4 and r6 for signed drag quotients. The zero in r4
     * also clears the activation state before either division. */
    register int32_t dx __asm__("r4") = 0;
    register int32_t dy __asm__("r6") = 0;
    if (entry->type == STEP_DRAG) {
        PI32_DIVIDE_SIGNED(dx, entry->dx * TRACK_SCALE, entry->duration);
        PI32_DIVIDE_SIGNED(dy, entry->dy * TRACK_SCALE, entry->duration);
    }
    track->dx = dx;
    track->dy = dy;
}

#pragma code_seg()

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
