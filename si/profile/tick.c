#include "profile/track.h"
#include "reconstruction/ram.h"

static bool pressed(const MotionTrack *track)
{
    return mapping_active(track->source);
}

static inline void cancel_contacts(unsigned type, uint8_t *cooldown)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        if (controller.tracks[i].type == type) {
            track_release(i);
            *cooldown = 30;
        }
    }
}

static void cancel(MotionTrack *track, unsigned index)
{
    if (!track->ticks) {
        track->active = 1;
        track->ticks = 1;
        return;
    }
    track_release(index);
    /* Finish releasing motion contacts before any stick can be reused. */
    cancel_contacts(MAP_MOTION, &controller.mapping.motion_cooldown);
    cancel_contacts(MAP_FOLLOW, &controller.mapping.cooldown[0]);
}

static inline void center(MotionTrack *track, unsigned index)
{
    MappingState *state = &controller.mapping;
    int x = state->gyro_x * track->scale_x / 6;
    int y = state->gyro_y * track->scale_y / 6;
    if (state->activity[1] > 0) {
        x += state->filtered_x[1] * track->duration / 80;
        y += state->filtered_y[1] * track->step / 80;
    }
    track->x += x;
    /* Restore the cooldown offset for the scan loop after the scale products. */
    __asm__("" : : "r"(offsetof(Controller, mapping.motion_cooldown)));
    track->y += y;
    track_clamp(index);
    state->anchor.x = (int16_t)track->x / 4;
    state->anchor.y = (int16_t)track->y / 4;
    track->active = (state->buttons >> 13) & 1;
    state->anchor.pressed = track->active;
}

static bool near_target(const MotionTrack *track)
{
    /* Live positions may be negative. The target stays unsigned. */
    int x = (int16_t)track->x;
    if (x >= track->target_x + 200)
        return false;
    int y = (int16_t)track->y;
    if (track->target_y >= y + 200)
        return false;
    return track->target_x < x + 200 && y < track->target_y + 200;
}

static void hold(unsigned index)
{
    MotionTrack *track = &controller.tracks[index];
    const MappingState *state = &controller.mapping;
    if (track->source >= BUTTON_SOURCES) {
        track_release(index);
        return;
    }
    /* A hold counts pressed frames in the horizontal delta slot. The
     * ordinary tick counter measures time since release. */
    if (state->buttons & (1u << track->source)) {
        if (track->ticks) {
            track->ticks = 0;
            track->held_ticks = 0;
        }
        track->held_ticks++;
    } else {
        if (!track->ticks && track->held_ticks < 12 && near_target(track)) {
            track_release(index);
            return;
        }
        track->ticks++;
    }
    if (track->ticks > track->duration * 10) {
        track_release(index);
        return;
    }
    if (track->delay) {
        track->delay--;
        return;
    }
    if (!track->active) {
        track->held_ticks = 0;
        track->active = 1;
    }
    if (track->ticks)
        return;
    track->x += state->gyro_x * (int8_t)track->scale_x / 48;
    track->y += state->gyro_y * (int8_t)track->scale_y / 48;
    track_clamp(index);
}

static void limit_pan(volatile uint16_t *coordinate, int16_t value)
{
    if (value <= -4096)
        *coordinate = -4096;
    else if (value >= 12284)
        *coordinate = 12284;
}

static void pan(MotionTrack *track)
{
    const MappingState *state = &controller.mapping;
    if (!track->active) {
        if (state->activity[1] <= 0)
            return;
        track->active = 1;
    }
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned type = controller.tracks[i].type;
        /* Easing suppresses repeat contacts but does not interrupt a pan. */
        if (type != MAP_EASE && TRACK_REPLACEABLE(type)) {
            track->engaged = 1;
            return;
        }
    }
    if (track->engaged == 1) {
        if (state->activity[1])
            return;
        track->engaged = 0;
    }
    /* Both raw halfwords are visible to the contact reader before clipping. */
    volatile MotionTrack *contact = track;
    int16_t x = track->x + state->filtered_x[1] * track->scale_x / 80;
    contact->x = x;
    int16_t y = track->y + state->filtered_y[1] * track->scale_y / 80;
    contact->y = y;
    limit_pan(&contact->x, x);
    limit_pan(&contact->y, y);
    track->active = 1;
    track_advance(track);
}

static void drag(MotionTrack *track)
{
    int dx = track->dx, dy = track->dy;
    if (track->ticks <= 3) {
        int scale = track->ticks == 0 ? 0 : track->ticks == 1 ? 2 : track->ticks < 3 ? 16 : 48;
        dx = dx * scale / 128;
        dy = dy * scale / 128;
    }
    track->x += dx;
    track->y += dy;
    track->active = 1;
    track_advance(track);
}

static void tick(unsigned index)
{
    MappingState *state = &controller.mapping;
    MotionTrack *track = &controller.tracks[index];
    /* A rebind during the source check takes effect at the next dispatch. */
    int8_t type = track->type;
    switch (type) {
        case MAP_DIRECT:
            if (!pressed(track))
                break;
            if (track->delay)
                track->delay--;
            else
                track->active = 1;
            return;
        case MAP_TAP: {
            uint8_t sample;
            controller.random_bytes(&sample, 1);
            sample >>= 6;
            if (track->ticks >= 4 + sample)
                break;
            track->active = 1;
            track_advance(track);
            return;
        }
        case MAP_DELAYED:
            if (!pressed(track))
                break;
            track->active = 1;
            return;
        case MAP_REPLACE: {
            if (!pressed(track))
                break;
            uint16_t age = track->ticks;
            if (age <= 4) {
                track->x++;
                track->y++;
            }
            track->active = 1;
            if (age < UINT8_MAX)
                track->ticks = age + 1;
            return;
        }
        case MAP_CANCEL_MOTION:
            cancel(track, index);
            return;
        case MAP_RELEASE: {
            if (mapping_active(track->source) == 1) {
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
                if (age >= 4) {
                    track_release(index);
                    age = track->ticks;
                }
            }
            if (age < UINT8_MAX)
                track->ticks = age + 1;
            return;
        }
        case MAP_FOLLOW:
            if (track->source == AXIS_SOURCE + STICK_LEFT)
                track_follow(index, STICK_LEFT);
            else if (track->source == AXIS_SOURCE + STICK_RIGHT)
                track_follow(index, STICK_RIGHT);
            else
                break;
            return;
        case MAP_MOTION:
            if (!state->motion_ticks)
                break;
            track->x += state->motion_dx;
            track->y += state->motion_dy;
            if (track_clamp(index) == 1)
                track_release(index);
            else {
                /* Publish the active byte of this slot after clamping. */
                unsigned offset = offsetof(Controller, tracks[0].active) + index * sizeof(*track);
                controller_memory.bytes[offset] = 1;
            }
            track_advance(track);
            return;
        case MAP_EASE:
            if (track->source == AXIS_SOURCE + STICK_LEFT)
                track_ease(index, STICK_LEFT);
            else if (track->source == AXIS_SOURCE + STICK_RIGHT)
                track_ease(index, STICK_RIGHT);
            else
                break;
            return;
        case MAP_LEFT_AXIS:
            track_trigger(index, track->duration & 1, STICK_LEFT);
            return;
        case MAP_RIGHT_AXIS:
            track_trigger(index, track->duration & 1, STICK_RIGHT);
            return;
        case MAP_AXIS_SWITCH:
            /* The first positive right-stick sample latches that stick
             * for the rest of this contact, even while activation waits. */
            if (!track->triggered && state->activity[STICK_RIGHT] > 0)
                track->triggered = 1;
            if (track->triggered)
                track_trigger(index, track->duration & 1, STICK_RIGHT);
            else
                track_trigger(index, track->duration & 1, STICK_LEFT);
            return;
        case MAP_PAN:
            if (!pressed(track))
                break;
            pan(track);
            return;
        case MAP_REPEAT:
            if (!pressed(track))
                break;
            track->active = track->ticks <= track->scale_x;
            track->ticks = track->ticks <= track->scale_x + track->scale_y ? track->ticks + 1 : 0;
            return;
        case MAP_MOTION_HELD:
            if (!pressed(track))
                break;
            if (track->delay) {
                track->delay--;
                return;
            }
            track->x += state->motion_dx;
            track->y += state->motion_dy;
            if (track_clamp(index) == 1) {
                track->active = 0;
                track->ticks = 0;
                track->delay = 2;
                track->x = track->target_x;
                track->y = track->target_y;
            } else {
                track->active = 1;
            }
            return;
        case MAP_CENTER:
            if (!state->anchor.locked)
                break;
            goto move_anchor;
        case MAP_CENTER_HELD:
            if (!pressed(track)) {
                state->anchor.locked = 0;
                break;
            }
        move_anchor:
            center(track, index);
            return;
        case MAP_DRAG: {
            uint8_t duration = track->duration;
            if (track->ticks < duration)
                drag(track);
            else if (!pressed(track))
                break;
            return;
        }
        case MAP_HOLD:
            hold(index);
            return;
        case MAP_SEQUENCE:
        case MAP_SEQUENCE_RELEASE:
        case MAP_SEQUENCE_HELD:
            track_sequence(index, (uint8_t)type);
            return;
    }
    track_release(index);
}

void mapping_tick(void)
{
    MappingState *state = &controller.mapping;
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        tick(i);

    if (state->suppression)
        state->suppression--;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned type = controller.tracks[i].type;
        if (TRACK_REPLACEABLE(type)) {
            state->suppression = 8;
            break;
        }
    }
    if (state->suppression) {
        for (unsigned i = 0; i < TRACK_COUNT; i++) {
            MotionTrack *track = &controller.tracks[i];
            if (track->type == MAP_REPEAT || track->type == MAP_DELAYED)
                track->active = 0;
        }
    }
}
