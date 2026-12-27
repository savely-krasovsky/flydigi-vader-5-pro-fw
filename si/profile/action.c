#include "profile/track.h"
#include "reconstruction/startup.h"
#include "reconstruction/ram.h"
#include <stdbool.h>

#define REPLACEABLE(kind)                                                                          \
    ((kind) == MAP_EASE || (kind) == MAP_LEFT_AXIS || (kind) == MAP_RIGHT_AXIS ||                  \
     (kind) == MAP_AXIS_SWITCH || (kind) == MAP_THRESHOLD || (kind) == MAP_LOCK_AXIS)

/* Ownership of an analog contact can pass to a button without releasing
 * the finger. Its active state survives a replacement. */
static void replace(const ButtonBinding *binding)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        MotionTrack *track = &controller.tracks[i];
        if (!REPLACEABLE(track->type))
            continue;
        track->type = binding->type;
        track->source = binding->source;
        track->x = binding->first * TRACK_SCALE;
        track->y = binding->second * TRACK_SCALE;
        track->target_x = track->x;
        track->target_y = track->y;
        track->ticks = 0;
        track->delay = 0;
        break;
    }
}

static void start_sequence(unsigned row)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_SEQUENCE && track->binding == (uint8_t)row)
            return;
        if (track->type == MAP_SEQUENCE_RELEASE && track->binding == (uint8_t)row)
            return;
        if (track->type == MAP_SEQUENCE_HELD && track->binding == (uint8_t)row)
            return;
    }
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        MotionTrack *track = &controller.tracks[i];
        if ((int8_t)track->type >= 0 || track->released)
            continue;
        track->active = 0;
        /* The profile can be replaced as soon as the contact is inactive.
         * Read the current record, including its owner, after claiming the slot. */
        const uint8_t *records = (const uint8_t *)&startup.mapping.buttons;
        const ButtonBinding *binding = (const void *)(records + row * sizeof *binding);
        const volatile uint8_t *type = &binding->type;
        track->type = *type;
        track->source = binding->source;
        track->next = binding->sequence.step;
        track->cancel = binding->sequence.cancel;
        track->binding = row;
        track_load_step(i, track->next);
        break;
    }
}

static void lock_center(void)
{
    controller.mapping.anchor.x = 1024;
    controller.mapping.anchor.y = 1024;
    MotionTrack *track = &controller.tracks[TRACK_COUNT - 1];
    track->active = 0;
    track->type = MAP_CENTER;
    track->source = UNBOUND;
    track->x = 4096;
    track->y = 4096;
    track->target_x = 4096;
    track->target_y = 4096;
    /* Publish the two gains independently before clearing the old timing. */
    volatile MotionTrack *center = track;
    center->scale_x = TRACK_SCALE;
    center->scale_y = TRACK_SCALE;
    track->duration = track->step = 0;
    track->dx = track->dy = 0;
    track->ticks = 0;
    track->delay = 0;
}

static void drag(unsigned row, int source)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        if (controller.tracks[i].type == MAP_DRAG && controller.tracks[i].source == source)
            return;

    uint8_t i = track_start_motion(row, 0);
    if (i >= TRACK_COUNT)
        return;
    MotionTrack *track = &controller.tracks[i];
    uint8_t duration = track->duration - 3;
    if (track->duration < 5) {
        duration = 2;
        track->duration = 5;
    }
    track->dx = (int8_t)track->scale_x * TRACK_SCALE / duration;
    track->dy = (int8_t)track->scale_y * TRACK_SCALE / duration;
}

static void motion_action(unsigned row, int source)
{
    MappingState *state = &controller.mapping;
    const MotionBinding *motion = &startup.mapping.motion[row];
    uint8_t released = 0;
    switch ((int8_t)motion->type) {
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
            for (uint8_t i = 0; i < TRACK_COUNT; i++) {
                /* A report can consume a release and hand the contact
                 * to the next owner before the scan advances. */
                MotionTrack *track = &controller.tracks[i];
                if (track->type == MAP_MOTION) {
                    track_release(i);
                    released = 1;
                }
                if (track->type == MAP_MOTION_HELD) {
                    track_release(i);
                    released = 1;
                }
                if (track->type == MAP_MOTION_PRIORITY) {
                    track_release(i);
                    released = 1;
                }
            }
            break;
        case MAP_CENTER:
        case MAP_CENTER_HELD:
            if (state->anchor.locked) {
                state->anchor.locked = 0;
                return;
            }
            state->anchor.locked = 1;
            if (state->motion_enabled == 1) {
                track_start_motion(row, 0);
                state->anchor.x = motion->x * 8;
                state->anchor.y = motion->y * 8;
            }
            return;
        case MAP_DRAG:
            drag(row, source);
            return;
        case MAP_HOLD:
            for (uint8_t i = 0; i < TRACK_COUNT; i++)
                if (controller.tracks[i].type == MAP_HOLD) {
                    track_release(i);
                    released = 1;
                }
            break;
        default:
            return;
    }
    if (released == 1)
        track_start_motion(row, 2);
    else
        track_start_motion(row, 0);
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
        switch ((int8_t)binding->type) {
            case MAP_DIRECT:
            case MAP_TAP:
            case MAP_CANCEL_MOTION:
            case MAP_RELEASE:
                track_start_button(row, 0);
                break;
            case MAP_DELAYED:
                for (uint8_t i = 0; i < TRACK_COUNT; i++)
                    if (REPLACEABLE(controller.tracks[i].type)) {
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
