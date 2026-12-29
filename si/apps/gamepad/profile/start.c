#include "apps/gamepad/profile/start.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/track.h"

enum { JITTER_DIVISOR = 8 };

/* A released contact still belongs to the next report. Keep the slot
 * reserved until the report producer clears its release flag. */
void track_start_button(Mapper *mapper, Mapping *mapping, uint8_t binding, uint8_t delay)
{
    for (uint8_t i = 0; i < TRACK_COUNT; ++i) {
        MotionTrack *track = &mapper->tracks[i];
        if ((int8_t)track->type >= 0 || track->released)
            continue;
        const ButtonBinding *button = &mapping->buttons[binding];

        track->active = 0;
        track->type = button->type;
        track->source = button->source;
        track->x = button->first * TRACK_SCALE;
        track->y = button->second * TRACK_SCALE;
        uint8_t adjustment[2];
        mapper->random_bytes(adjustment, sizeof adjustment);
        track->x += (int8_t)adjustment[0] / JITTER_DIVISOR;
        track->y += (int8_t)adjustment[1] / JITTER_DIVISOR;
        track->target_x = track->x;
        track->target_y = track->y;
        track->ticks = 0;
        track->delay = delay;
        break;
    }
}

uint8_t track_start_motion(Mapper *mapper, Mapping *mapping, uint8_t binding, uint8_t delay)
{
    unsigned i;
    for (i = 0; i < TRACK_COUNT; ++i) {
        MotionTrack *track = &mapper->tracks[i];
        if ((int8_t)track->type >= 0 || track->released)
            continue;
        const MotionBinding *motion = &mapping->motion[binding];

        track->active = 0;
        track->type = motion->type;
        track->source = motion->source;
        track->x = motion->x * TRACK_SCALE;
        track->y = motion->y * TRACK_SCALE;
        uint8_t adjustment[2];
        mapper->random_bytes(adjustment, sizeof adjustment);
        track->x += (int8_t)adjustment[0] / JITTER_DIVISOR;
        track->y += (int8_t)adjustment[1] / JITTER_DIVISOR;
        track->target_x = track->x;
        track->target_y = track->y;
        track->scale_x = motion->scale_x;
        track->scale_y = motion->scale_y;
        track->duration = motion->curve_x;
        track->step = motion->curve_y;
        track->dx = 0;
        track->dy = 0;
        track->ticks = 0;
        track->delay = delay;
        track->engaged = 0;
        track->triggered = 0;
        break;
    }
    return i;
}

void track_start_axis(Mapper *mapper, Mapping *mapping, uint8_t source)
{
    unsigned axis = (uint8_t)(source - AXIS_SOURCE);
    if (axis >= AXIS_BINDINGS)
        return;
    const AxisBinding *entry = &mapping->axes[axis];
    if (entry->type != MAP_FOLLOW && entry->type != MAP_EASE)
        return;
    for (uint8_t i = 0; i < TRACK_COUNT; ++i) {
        MotionTrack *track = &mapper->tracks[i];
        if ((int8_t)track->type >= 0 || track->released)
            continue;

        track->active = 0;
        track->type = entry->type;
        track->source = source;
        track->x = entry->x * TRACK_SCALE;
        track->y = entry->y * TRACK_SCALE;
        if (entry->type == MAP_FOLLOW) {
            uint8_t adjustment[2];
            mapper->random_bytes(adjustment, sizeof adjustment);
            track->x += (int8_t)adjustment[0] / JITTER_DIVISOR;
            track->y += (int8_t)adjustment[1] / JITTER_DIVISOR;
        }
        track->target_x = track->x;
        track->target_y = track->y;
        track->scale_x = entry->scale_x;
        track->scale_y = entry->scale_y;
        track->ticks = 0;
        track->delay = entry->delay;
        track->followed = 0;
        track->direction = 0;
        mapper->state.cooldown[axis] = 3;
        break;
    }
}
