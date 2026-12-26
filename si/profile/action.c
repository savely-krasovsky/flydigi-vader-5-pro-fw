#include "profile/track.h"
#include "reconstruction/startup.h"
#include "reconstruction/ram.h"
#include <stdbool.h>

/* Ownership of an analog contact can pass to a button without releasing
 * the finger. Its active state survives a replacement. */
static MotionTrack *replaceable(void)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        MotionTrack *track = &controller.tracks[i];
        switch (track->type) {
            case MAP_EASE:
            case MAP_LEFT_AXIS:
            case MAP_RIGHT_AXIS:
            case MAP_AXIS_SWITCH:
            case MAP_THRESHOLD:
            case MAP_LOCK_AXIS:
                return track;
        }
    }
    return NULL;
}

static void replace(const ButtonBinding *binding)
{
    MotionTrack *track = replaceable();
    if (!track)
        return;
    track->type = binding->type;
    track->source = binding->source;
    track->x = track->target_x = binding->first * TRACK_SCALE;
    track->y = track->target_y = binding->second * TRACK_SCALE;
    track->ticks = 0;
    track->delay = 0;
}

static void start_sequence(unsigned row)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type >= MAP_SEQUENCE && track->type <= MAP_SEQUENCE_HELD &&
            track->binding == row)
            return;
    }
    unsigned i = track_available();
    if (i == TRACK_COUNT)
        return;
    const ButtonBinding *binding = &startup.mapping.buttons[row];
    MotionTrack *track = &controller.tracks[i];
    track->active = 0;
    track->type = binding->type;
    track->source = binding->source;
    track->next = binding->first;
    track->cancel = binding->second;
    track->binding = row;
    track_load_step(i, binding->first);
}

static void lock_center(void)
{
    controller.mapping.anchor.x = 1024;
    controller.mapping.anchor.y = 1024;
    MotionTrack *track = &controller.tracks[TRACK_COUNT - 1];
    track->active = 0;
    track->type = MAP_CENTER;
    track->source = UNBOUND;
    track->x = track->y = 4096;
    track->target_x = track->target_y = 4096;
    track->scale_x = track->scale_y = TRACK_SCALE;
    track->duration = track->step = 0;
    track->dx = track->dy = 0;
    track->ticks = 0;
    track->delay = 0;
}

static void drag(unsigned row, int source)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        if (controller.tracks[i].type == MAP_DRAG && controller.tracks[i].source == source)
            return;

    unsigned i = track_start_motion(row, 0);
    if (i == TRACK_COUNT)
        return;
    MotionTrack *track = &controller.tracks[i];
    if (track->duration < 5)
        track->duration = 5;
    int duration = track->duration - 3;
    track->dx = (int8_t)track->scale_x * TRACK_SCALE / duration;
    track->dy = (int8_t)track->scale_y * TRACK_SCALE / duration;
}

static void motion_action(unsigned row, int source)
{
    MappingState *state = &controller.mapping;
    const MotionBinding *motion = &startup.mapping.motion[row];
    unsigned delay = 0;
    switch (motion->type) {
        case MAP_TOGGLE:
            state->toggle = !state->toggle;
            return;
        case MAP_LEFT_AXIS:
        case MAP_RIGHT_AXIS:
        case MAP_AXIS_SWITCH:
        case MAP_PAN:
        case MAP_REPEAT:
            break;
        case MAP_LOCK_AXIS:
            if (!state->anchor.locked) {
                state->anchor.locked = 1;
                if (state->motion_enabled == 1)
                    lock_center();
            }
            break;
        case MAP_MOTION_HELD:
            for (unsigned i = 0; i < TRACK_COUNT; i++) {
                /* A report can consume a release and hand the contact
                 * to the next owner before the scan advances. */
                MotionTrack *track = &controller.tracks[i];
                if (track->type == MAP_MOTION) {
                    track_release(i);
                    delay = 2;
                }
                if (track->type == MAP_MOTION_HELD) {
                    track_release(i);
                    delay = 2;
                }
                if (track->type == MAP_MOTION_PRIORITY) {
                    track_release(i);
                    delay = 2;
                }
            }
            break;
        case MAP_CENTER:
        case MAP_CENTER_HELD:
            state->anchor.locked = !state->anchor.locked;
            if (state->anchor.locked && state->motion_enabled == 1) {
                track_start_motion(row, 0);
                state->anchor.x = motion->x * 8;
                state->anchor.y = motion->y * 8;
            }
            return;
        case MAP_DRAG:
            drag(row, source);
            return;
        case MAP_HOLD:
            for (unsigned i = 0; i < TRACK_COUNT; i++)
                if (controller.tracks[i].type == MAP_HOLD) {
                    track_release(i);
                    delay = 2;
                }
            break;
        default:
            return;
    }
    track_start_motion(row, delay);
}

/* Multiple entries can bind to the same edge. A matching disabled row
 * stops both scans, including the remaining motion bindings. */
void mapping_press(int source)
{
    for (unsigned row = 0; row < BUTTON_BINDINGS; row++) {
        const ButtonBinding *binding = &startup.mapping.buttons[row];
        if ((int8_t)binding->source != source)
            continue;
        if ((int8_t)binding->type <= 0)
            return;
        switch (binding->type) {
            case MAP_DIRECT:
            case MAP_TAP:
            case MAP_CANCEL_MOTION:
            case MAP_RELEASE:
                track_start_button(row, 0);
                break;
            case MAP_DELAYED:
                if (replaceable()) {
                    track_start_button(row, 8);
                    return;
                }
                track_start_button(row, 0);
                break;
            case MAP_REPLACE:
                replace(binding);
                break;
            case MAP_PULSE:
                controller.mapping.pulse_ticks = 18;
                break;
            case MAP_SEQUENCE:
            case MAP_SEQUENCE_RELEASE:
            case MAP_SEQUENCE_HELD:
                start_sequence(row);
                break;
        }
    }
    for (unsigned row = 0; row < MOTION_BINDINGS; row++) {
        const MotionBinding *motion = &startup.mapping.motion[row];
        if ((int8_t)motion->source != source)
            continue;
        if ((int8_t)motion->type <= 0)
            return;
        motion_action(row, source);
    }
}
