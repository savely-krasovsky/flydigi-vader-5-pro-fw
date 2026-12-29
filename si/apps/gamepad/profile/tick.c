#include "apps/gamepad/profile/tick.h"
#include "apps/gamepad/include/buttons.h"
#include "apps/gamepad/profile/follow.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/sequence.h"
#include "apps/gamepad/profile/track.h"
#include "apps/gamepad/profile/trigger.h"

enum {
    CANCEL_COOLDOWN = 30,
    TAP_TICKS = 4,
    NUDGE_TICKS = 4,
    RELEASE_TICKS = 4,
    HOLD_TAP_TICKS = 12, /* A shorter press lifts the held contact again. */
    NEAR = 200,
    CENTER_GYRO_DIVISOR = 6,
    PAN_MARGIN = 4096, /* A pan may leave the screen this far. */
    SUPPRESSION_TICKS = 8,
    CLIPPED_DELAY = 2,
    DRAG_SCALE = 128
};

static bool pressed(Mapper *mapper, const MotionTrack *track)
{
    return mapping_active(mapper, (int8_t)track->source);
}

static inline void cancel_contacts(Mapper *mapper, unsigned type, uint8_t *cooldown)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        if (mapper->tracks[i].type == type) {
            track_release(mapper, i);
            *cooldown = CANCEL_COOLDOWN;
        }
    }
}

static void cancel(Mapper *mapper, MotionTrack *track, unsigned index)
{
    if (!track->ticks) {
        track->active = 1;
        track->ticks = 1;
        return;
    }
    track_release(mapper, index);
    /* Finish releasing motion contacts before any stick can be reused. */
    cancel_contacts(mapper, MAP_MOTION, &mapper->state.motion_cooldown);
    cancel_contacts(mapper, MAP_FOLLOW, &mapper->state.cooldown[STICK_LEFT]);
}

static inline void center(Mapper *mapper, MotionTrack *track, unsigned index)
{
    MappingState *state = &mapper->state;
    int x = state->gyro_x * track->scale_x / CENTER_GYRO_DIVISOR;
    int y = state->gyro_y * track->scale_y / CENTER_GYRO_DIVISOR;
    if (state->activity[STICK_RIGHT] > 0) {
        x += state->filtered_x[STICK_RIGHT] * track->duration / STICK_DIVISOR;
        y += state->filtered_y[STICK_RIGHT] * track->step / STICK_DIVISOR;
    }
    track->x += x;
    track->y += y;
    track_clamp(mapper, index);
    state->anchor.x = (int16_t)track->x / ANCHOR_DIVISOR;
    state->anchor.y = (int16_t)track->y / ANCHOR_DIVISOR;
    track->active = (state->buttons >> RT) & 1;
    state->anchor.pressed = track->active;
}

static bool near_target(const MotionTrack *track)
{
    /* Live positions may be negative. The target stays unsigned. */
    int x = (int16_t)track->x;
    if (x >= track->target_x + NEAR)
        return false;
    int y = (int16_t)track->y;
    if (track->target_y >= y + NEAR)
        return false;
    return track->target_x < x + NEAR && y < track->target_y + NEAR;
}

/* The functions below move a contact by one tick. False releases it. */

static bool hold(Mapper *mapper, MotionTrack *track, unsigned index)
{
    enum { TICKS_PER_UNIT = 10 };
    const MappingState *state = &mapper->state;
    if (track->source >= BUTTON_SOURCES)
        return false;
    /* A hold counts pressed frames in the horizontal delta slot. The
     * ordinary tick counter measures time since release. */
    if (state->buttons & (1u << track->source)) {
        if (track->ticks) {
            track->ticks = 0;
            track->held_ticks = 0;
        }
        track->held_ticks++;
    } else {
        if (!track->ticks && track->held_ticks < HOLD_TAP_TICKS && near_target(track))
            return false;
        track->ticks++;
    }
    if (track->ticks > track->duration * TICKS_PER_UNIT)
        return false;
    if (track->delay) {
        track->delay--;
        return true;
    }
    if (!track->active) {
        track->held_ticks = 0;
        track->active = 1;
    }
    if (track->ticks)
        return true;
    track->x += state->gyro_x * (int8_t)track->scale_x / GYRO_DIVISOR;
    track->y += state->gyro_y * (int8_t)track->scale_y / GYRO_DIVISOR;
    track_clamp(mapper, index);
    return true;
}

static void limit_pan(volatile uint16_t *coordinate, int16_t value)
{
    if (value <= -PAN_MARGIN)
        *coordinate = -PAN_MARGIN;
    else if (value >= TRACK_LAST + PAN_MARGIN)
        *coordinate = TRACK_LAST + PAN_MARGIN;
}

static void pan(Mapper *mapper, MotionTrack *track)
{
    const MappingState *state = &mapper->state;
    if (!track->active) {
        if (state->activity[STICK_RIGHT] <= 0)
            return;
        track->active = 1;
    }
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned type = mapper->tracks[i].type;
        /* Easing suppresses repeat contacts but does not interrupt a pan. */
        if (type != MAP_EASE && TRACK_REPLACEABLE(type)) {
            track->engaged = 1;
            return;
        }
    }
    if (track->engaged == 1) {
        if (state->activity[STICK_RIGHT])
            return;
        track->engaged = 0;
    }
    /* Both raw halfwords are visible to the contact reader before clipping. */
    volatile MotionTrack *contact = track;
    int16_t x =
        (int16_t)(track->x + state->filtered_x[STICK_RIGHT] * track->scale_x / STICK_DIVISOR);
    contact->x = x;
    int16_t y =
        (int16_t)(track->y + state->filtered_y[STICK_RIGHT] * track->scale_y / STICK_DIVISOR);
    contact->y = y;
    limit_pan(&contact->x, x);
    limit_pan(&contact->y, y);
    track->active = 1;
    track_advance(track);
}

static void drag(MotionTrack *track)
{
    static const uint8_t start_scale[] = {0, 2, 16, 48};
    int dx = track->dx, dy = track->dy;
    if (track->ticks < sizeof start_scale) {
        int scale = start_scale[track->ticks];
        dx = dx * scale / DRAG_SCALE;
        dy = dy * scale / DRAG_SCALE;
    }
    track->x += dx;
    track->y += dy;
    track->active = 1;
    track_advance(track);
}

static bool direct(Mapper *mapper, MotionTrack *track)
{
    if (!pressed(mapper, track))
        return false;
    if (track->delay)
        track->delay--;
    else
        track->active = 1;
    return true;
}

static bool tap(Mapper *mapper, MotionTrack *track)
{
    uint8_t extra;
    mapper->random_bytes(&extra, 1);
    extra >>= 6;
    if (track->ticks >= TAP_TICKS + extra)
        return false;
    track->active = 1;
    track_advance(track);
    return true;
}

/* The first ticks nudge the contact, so that it does not stand still. */
static bool replace(Mapper *mapper, MotionTrack *track)
{
    if (!pressed(mapper, track))
        return false;
    uint16_t age = track->ticks;
    if (age <= NUDGE_TICKS) {
        track->x++;
        track->y++;
    }
    track->active = 1;
    if (age < UINT8_MAX)
        track->ticks = age + 1;
    return true;
}

/* A contact that goes down when the button is let go. */
static void tap_on_release(Mapper *mapper, MotionTrack *track, unsigned index)
{
    if (mapping_active(mapper, (int8_t)track->source) == 1) {
        track->active = 0;
        track->ticks = 0;
        return;
    }
    uint16_t age;
    if (!track->active) {
        track->active = 1;
        age = 0;
        /* Publish zero before counting the first released frame. */
        ((volatile MotionTrack *)track)->ticks = age;
    } else {
        age = track->ticks;
        if (age >= RELEASE_TICKS) {
            track_release(mapper, index);
            age = track->ticks;
        }
    }
    if (age < UINT8_MAX)
        track->ticks = age + 1;
}

/* The stick whose contact a track is, or AXIS_BINDINGS if it is none. */
static unsigned track_stick(const MotionTrack *track)
{
    if (track->source == AXIS_SOURCE + STICK_LEFT)
        return STICK_LEFT;
    if (track->source == AXIS_SOURCE + STICK_RIGHT)
        return STICK_RIGHT;
    return AXIS_BINDINGS;
}

static bool motion(Mapper *mapper, MotionTrack *track, unsigned index)
{
    const MappingState *state = &mapper->state;
    if (!state->motion_ticks)
        return false;
    track->x += state->motion_dx;
    track->y += state->motion_dy;
    if (track_clamp(mapper, index) == 1)
        track_release(mapper, index);
    else
        track->active = 1;
    track_advance(track);
    return true;
}

static void axis_switch(Mapper *mapper, Mapping *mapping, MotionTrack *track, unsigned index)
{
    /* The first positive right-stick sample latches that stick
     * for the rest of this contact, even while activation waits. */
    if (!track->triggered && mapper->state.activity[STICK_RIGHT] > 0)
        track->triggered = 1;
    track_trigger(mapper, mapping, index, track->duration & AXIS_INVERTED,
                  track->triggered ? STICK_RIGHT : STICK_LEFT);
}

static bool repeat(Mapper *mapper, MotionTrack *track)
{
    if (!pressed(mapper, track))
        return false;
    track->active = track->ticks <= track->scale_x;
    track->ticks = track->ticks <= track->scale_x + track->scale_y ? track->ticks + 1 : 0;
    return true;
}

/* At the edge of the screen the contact is lifted and starts again. */
static bool motion_held(Mapper *mapper, MotionTrack *track, unsigned index)
{
    const MappingState *state = &mapper->state;
    if (!pressed(mapper, track))
        return false;
    if (track->delay) {
        track->delay--;
        return true;
    }
    track->x += state->motion_dx;
    track->y += state->motion_dy;
    if (track_clamp(mapper, index) == 1) {
        track->active = 0;
        track->ticks = 0;
        track->delay = CLIPPED_DELAY;
        track->x = track->target_x;
        track->y = track->target_y;
    } else {
        track->active = 1;
    }
    return true;
}

static bool center_held(Mapper *mapper, MotionTrack *track, unsigned index)
{
    if (!pressed(mapper, track)) {
        mapper->state.anchor.locked = 0;
        return false;
    }
    center(mapper, track, index);
    return true;
}

static bool move(Mapper *mapper, Mapping *mapping, MotionTrack *track, unsigned index)
{
    /* A rebind during the source check takes effect at the next dispatch. */
    int8_t type = (int8_t)track->type;
    switch (type) {
        case MAP_DIRECT:
            return direct(mapper, track);
        case MAP_TAP:
            return tap(mapper, track);
        case MAP_DELAYED:
            if (!pressed(mapper, track))
                return false;
            track->active = 1;
            return true;
        case MAP_REPLACE:
            return replace(mapper, track);
        case MAP_CANCEL_MOTION:
            cancel(mapper, track, index);
            return true;
        case MAP_RELEASE:
            tap_on_release(mapper, track, index);
            return true;
        case MAP_FOLLOW:
            if (track_stick(track) == AXIS_BINDINGS)
                return false;
            track_follow(mapper, mapping, index, track_stick(track));
            return true;
        case MAP_MOTION:
            return motion(mapper, track, index);
        case MAP_EASE:
            if (track_stick(track) == AXIS_BINDINGS)
                return false;
            track_ease(mapper, index, track_stick(track));
            return true;
        case MAP_LEFT_AXIS:
            track_trigger(mapper, mapping, index, track->duration & AXIS_INVERTED, STICK_LEFT);
            return true;
        case MAP_RIGHT_AXIS:
            track_trigger(mapper, mapping, index, track->duration & AXIS_INVERTED, STICK_RIGHT);
            return true;
        case MAP_AXIS_SWITCH:
            axis_switch(mapper, mapping, track, index);
            return true;
        case MAP_PAN:
            if (!pressed(mapper, track))
                return false;
            pan(mapper, track);
            return true;
        case MAP_REPEAT:
            return repeat(mapper, track);
        case MAP_MOTION_HELD:
            return motion_held(mapper, track, index);
        case MAP_CENTER:
            if (!mapper->state.anchor.locked)
                return false;
            center(mapper, track, index);
            return true;
        case MAP_CENTER_HELD:
            return center_held(mapper, track, index);
        case MAP_DRAG:
            if (track->ticks >= track->duration)
                return pressed(mapper, track);
            drag(track);
            return true;
        case MAP_HOLD:
            return hold(mapper, track, index);
        case MAP_SEQUENCE:
        case MAP_SEQUENCE_RELEASE:
        case MAP_SEQUENCE_HELD:
            track_sequence(mapper, mapping, index, (uint8_t)type);
            return true;
        default:
            return false;
    }
}

void mapping_tick(Mapper *mapper, Mapping *mapping)
{
    MappingState *state = &mapper->state;
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        if (!move(mapper, mapping, &mapper->tracks[i], i))
            track_release(mapper, i);

    if (state->suppression)
        state->suppression--;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned type = mapper->tracks[i].type;
        if (TRACK_REPLACEABLE(type)) {
            state->suppression = SUPPRESSION_TICKS;
            break;
        }
    }
    if (state->suppression) {
        for (unsigned i = 0; i < TRACK_COUNT; i++) {
            MotionTrack *track = &mapper->tracks[i];
            if (track->type == MAP_REPEAT || track->type == MAP_DELAYED)
                track->active = 0;
        }
    }
}
