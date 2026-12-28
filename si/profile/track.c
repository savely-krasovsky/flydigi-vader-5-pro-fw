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

/* Keep the release in LTO for the callers in the input scan. The linker
 * places track_load_step just after this entry for its short tail branch. */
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

#pragma code_seg()

uint8_t track_clamp(unsigned index)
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
