#include "profile/track.h"
#include "reconstruction/ram.h"
#include <stdbool.h>

/* A released contact is still visible to the next touch report. The
 * report producer clears its release flag before the slot can be reused. */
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

static void start(MotionTrack *track, uint8_t type, uint8_t source, uint8_t x, uint8_t y,
                  bool jitter)
{
    track->active = 0;
    track->type = type;
    track->source = source;
    track->x = x * TRACK_SCALE;
    track->y = y * TRACK_SCALE;
    if (jitter) {
        uint8_t adjustment[2];
        controller.random_bytes(adjustment, sizeof adjustment);
        track->x += (int8_t)adjustment[0] / 8;
        track->y += (int8_t)adjustment[1] / 8;
    }
    track->target_x = track->x;
    track->target_y = track->y;
    track->ticks = 0;
}

void track_start_button(unsigned binding, uint8_t delay)
{
    unsigned i = track_available();
    if (i == TRACK_COUNT)
        return;
    const ButtonBinding *button = &mapping.buttons[binding];
    MotionTrack *track = &controller.tracks[i];
    start(track, button->type, button->source, button->first, button->second, true);
    track->delay = delay;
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

unsigned track_start_motion(unsigned binding, uint8_t delay)
{
    unsigned i = track_available();
    if (i == TRACK_COUNT)
        return i;
    const MotionBinding *motion = &mapping.motion[binding];
    MotionTrack *track = &controller.tracks[i];
    start(track, motion->type, motion->source, motion->x, motion->y, true);
    track->scale_x = motion->scale_x;
    track->scale_y = motion->scale_y;
    track->duration = motion->curve_x;
    track->step = motion->curve_y;
    track->dx = track->dy = 0;
    track->delay = delay;
    track->engaged = 0;
    track->triggered = 0;
    return i;
}

void track_start_axis(uint8_t source)
{
    unsigned axis = (uint8_t)(source - AXIS_SOURCE);
    if (axis >= AXIS_BINDINGS)
        return;
    const AxisBinding *entry = &mapping.axes[axis];
    if (entry->type != MAP_FOLLOW && entry->type != MAP_EASE)
        return;
    unsigned i = track_available();
    if (i == TRACK_COUNT)
        return;
    MotionTrack *track = &controller.tracks[i];
    start(track, entry->type, source, entry->x, entry->y, entry->type == MAP_FOLLOW);
    track->scale_x = entry->scale_x;
    track->scale_y = entry->scale_y;
    track->delay = entry->options[1];
    track->followed = 0;
    track->direction = 0;
    controller.mapping.cooldown[axis] = 3;
}

static bool clamp_coordinate(uint16_t *value)
{
    enum { LAST = 8188 };
    int16_t position = *value;
    if (position <= 0)
        *value = 0;
    else if (position >= LAST)
        *value = LAST;
    else
        return false;
    return true;
}

bool track_clamp(unsigned index)
{
    MotionTrack *track = &controller.tracks[index];
    bool x = clamp_coordinate(&track->x);
    bool y = clamp_coordinate(&track->y);
    return x || y;
}
