#include "apps/gamepad/profile/action.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/start.h"
#include "apps/gamepad/profile/track.h"
#include <stdbool.h>

enum { DELAYED_TICKS = 8, RESTART_TICKS = 2, PULSE_TICKS = 18 };

/* Ownership of an analog contact can pass to a button without releasing
 * the finger. Its active state survives a replacement. */
static void replace(Mapper *mapper, const ButtonBinding *binding)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        MotionTrack *track = &mapper->tracks[i];
        if (!TRACK_REPLACEABLE(track->type))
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

static void start_sequence(Mapper *mapper, Mapping *mapping, unsigned row)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &mapper->tracks[i];
        if ((track->type == MAP_SEQUENCE || track->type == MAP_SEQUENCE_RELEASE ||
             track->type == MAP_SEQUENCE_HELD) &&
            track->binding == (uint8_t)row)
            return;
    }
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        MotionTrack *track = &mapper->tracks[i];
        if ((int8_t)track->type >= 0 || track->released)
            continue;
        track->active = 0;
        /* The profile can be replaced as soon as the contact is inactive.
         * Read the current record, including its owner, after claiming the slot. */
        const uint8_t *records = (const uint8_t *)&mapping->buttons;
        const ButtonBinding *binding = (const void *)(records + row * sizeof *binding);
        const volatile uint8_t *type = &binding->type;
        track->type = *type;
        track->source = binding->source;
        track->next = binding->sequence.step;
        track->cancel = binding->sequence.cancel;
        track->binding = row;
        track_load_step(mapper, mapping, i, (int8_t)track->next);
        break;
    }
}

static void lock_center(Mapper *mapper)
{
    mapper->state.anchor.x = TRACK_CENTER / ANCHOR_DIVISOR;
    mapper->state.anchor.y = TRACK_CENTER / ANCHOR_DIVISOR;
    MotionTrack *track = &mapper->tracks[TRACK_COUNT - 1];
    track->active = 0;
    track->type = MAP_CENTER;
    track->source = UNBOUND;
    track->x = TRACK_CENTER;
    track->y = TRACK_CENTER;
    track->target_x = TRACK_CENTER;
    track->target_y = TRACK_CENTER;
    /* Publish the two gains independently before clearing the old timing. */
    volatile MotionTrack *center = track;
    center->scale_x = TRACK_SCALE;
    center->scale_y = TRACK_SCALE;
    track->duration = track->step = 0;
    track->dx = track->dy = 0;
    track->ticks = 0;
    track->delay = 0;
}

static void drag(Mapper *mapper, Mapping *mapping, unsigned row, int source)
{
    /* The first ticks of a drag are slowed down and cover next to nothing. */
    enum { SLOW_TICKS = 3, SHORTEST = 5 };
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        if (mapper->tracks[i].type == MAP_DRAG && mapper->tracks[i].source == source)
            return;

    uint8_t i = track_start_motion(mapper, mapping, row, 0);
    if (i >= TRACK_COUNT)
        return;
    MotionTrack *track = &mapper->tracks[i];
    uint8_t duration = track->duration - SLOW_TICKS;
    if (track->duration < SHORTEST) {
        duration = SHORTEST - SLOW_TICKS;
        track->duration = SHORTEST;
    }
    track->dx = (int16_t)((int8_t)track->scale_x * TRACK_SCALE / duration);
    track->dy = (int16_t)((int8_t)track->scale_y * TRACK_SCALE / duration);
}

static bool release_motions(Mapper *mapper)
{
    bool released = false;
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        /* A report can consume a release and hand the contact
         * to the next owner before the scan advances. */
        const MotionTrack *track = &mapper->tracks[i];
        if (track->type == MAP_MOTION) {
            track_release(mapper, i);
            released = true;
        }
        if (track->type == MAP_MOTION_HELD) {
            track_release(mapper, i);
            released = true;
        }
        if (track->type == MAP_MOTION_PRIORITY) {
            track_release(mapper, i);
            released = true;
        }
    }
    return released;
}

static bool release_holds(Mapper *mapper)
{
    bool released = false;
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        if (mapper->tracks[i].type == MAP_HOLD) {
            track_release(mapper, i);
            released = true;
        }
    return released;
}

static void toggle_center(Mapper *mapper, Mapping *mapping, unsigned row,
                          const MotionBinding *motion)
{
    MappingState *state = &mapper->state;
    if (state->anchor.locked) {
        state->anchor.locked = 0;
        return;
    }
    state->anchor.locked = 1;
    if (state->motion_enabled == 1) {
        track_start_motion(mapper, mapping, row, 0);
        state->anchor.x = motion->x * (TRACK_SCALE / ANCHOR_DIVISOR);
        state->anchor.y = motion->y * (TRACK_SCALE / ANCHOR_DIVISOR);
    }
}

static void motion_action(Mapper *mapper, Mapping *mapping, unsigned row, int source)
{
    MappingState *state = &mapper->state;
    const MotionBinding *motion = &mapping->motion[row];
    bool released = false;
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
                    lock_center(mapper);
            }
            break;
        case MAP_MOTION_HELD:
            released = release_motions(mapper);
            break;
        case MAP_CENTER:
        case MAP_CENTER_HELD:
            toggle_center(mapper, mapping, row, motion);
            return;
        case MAP_DRAG:
            drag(mapper, mapping, row, source);
            return;
        case MAP_HOLD:
            released = release_holds(mapper);
            break;
        default:
            return;
    }
    track_start_motion(mapper, mapping, row, released ? RESTART_TICKS : 0);
}

/* The press waits while a stick owns a contact that has to be lifted first. */
static bool start_delayed(Mapper *mapper, Mapping *mapping, unsigned row)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        if (TRACK_REPLACEABLE(mapper->tracks[i].type)) {
            track_start_button(mapper, mapping, row, DELAYED_TICKS);
            return false;
        }
    track_start_button(mapper, mapping, row, 0);
    return true;
}

/* False ends the search for other bindings of the button. */
static bool button_action(Mapper *mapper, Mapping *mapping, unsigned row,
                          const ButtonBinding *binding)
{
    switch ((int8_t)binding->type) {
        case MAP_DIRECT:
        case MAP_TAP:
        case MAP_CANCEL_MOTION:
        case MAP_RELEASE:
            track_start_button(mapper, mapping, row, 0);
            break;
        case MAP_DELAYED:
            return start_delayed(mapper, mapping, row);
        case MAP_REPLACE:
            replace(mapper, binding);
            break;
        case MAP_PULSE:
            mapper->state.pulse_ticks = PULSE_TICKS;
            break;
        case MAP_SEQUENCE:
        case MAP_SEQUENCE_RELEASE:
        case MAP_SEQUENCE_HELD:
            start_sequence(mapper, mapping, row);
            break;
        default:
            break;
    }
    return true;
}

/* Multiple entries can bind to the same edge. A matching disabled row
 * stops both scans, including the remaining motion bindings. */
void mapping_press(Mapper *mapper, Mapping *mapping, int source)
{
    for (unsigned row = 0; row < BUTTON_BINDINGS; row++) {
        const ButtonBinding *binding = &mapping->buttons[row];
        if ((int8_t)binding->source != source)
            continue;
        if ((int8_t)binding->type <= 0)
            return;
        /* A delayed press that has to wait is the last one of its edge. */
        if (!button_action(mapper, mapping, row, binding))
            return;
    }
    for (unsigned row = 0; row < MOTION_BINDINGS; row++) {
        const MotionBinding *motion = &mapping->motion[row];
        if ((int8_t)motion->source != source)
            continue;
        if ((int8_t)motion->type <= 0)
            return;
        motion_action(mapper, mapping, row, source);
    }
}
