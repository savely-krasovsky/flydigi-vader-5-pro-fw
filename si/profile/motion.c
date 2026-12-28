#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"

enum { STICK_SCALE = 80, GYRO_SCALE = 48, HELD_TICKS = 2 };

typedef struct {
    int16_t x, y;
} Movement;

static int16_t stick_delta(int16_t position, int8_t gain)
{
    return position * gain / STICK_SCALE;
}

static int scaled_gyro(int16_t rate, int8_t gain)
{
    return rate * gain / GYRO_SCALE;
}

static int16_t gyro_delta(int16_t rate, int8_t gain)
{
    return scaled_gyro(rate, gain);
}

static inline void curved_stick(int16_t *dx, int16_t *dy, unsigned axis, int8_t activity)
{
    const MappingState *state = &controller.mapping;
    *dx = state->filtered_x[axis];
    *dy = state->filtered_y[axis];
    axis_curve(dx, dy, activity);
}

/* The stick is sampled before the curve. Its gains can change during the call. */
static inline void axis_movement(int16_t *dx, int16_t *dy, unsigned axis, int8_t activity)
{
    curved_stick(dx, dy, axis, activity);
    const AxisBinding *binding = &startup.mapping.axes[axis];
    *dx = stick_delta(*dx, binding->scale_x);
    *dy = stick_delta(*dy, binding->scale_y);
}

static inline bool read_stick(int16_t *dx, int16_t *dy, bool held)
{
    const MappingState *state = &controller.mapping;
    const AxisBinding *right = &startup.mapping.axes[STICK_RIGHT];
    /* A threshold on a held track can select the right stick at rest. */
    bool use_right;
    if (held)
        use_right =
            (right->type != MAP_DIRECTION && state->activity[STICK_RIGHT] > 0) || right->threshold;
    else
        use_right =
            state->activity[STICK_RIGHT] > 0 && (right->type != MAP_DIRECTION || right->threshold);
    if (use_right) {
        curved_stick(dx, dy, STICK_RIGHT, state->activity[STICK_RIGHT]);
        return true;
    }
    const AxisBinding *auxiliary = &startup.mapping.axes[STICK_VIRTUAL];
    int8_t activity = state->activity[STICK_VIRTUAL];
    if (activity <= 0 || (auxiliary->type == MAP_DIRECTION && !auxiliary->threshold))
        return false;
    curved_stick(dx, dy, STICK_VIRTUAL, activity);
    return true;
}

/* Complete the scratch pair before adding the gyro. */
static inline void store_curve_y(volatile int16_t *dy, int16_t y)
{
    *dy = y;
}

static void held_motion(int16_t *dx, int16_t *dy, Movement gyro, const MotionTrack *track)
{
    if (read_stick(dx, dy, true)) {
        *dx = stick_delta(*dx, track->curve_x);
        store_curve_y(dy, stick_delta(*dy, track->curve_y));
    } else {
        *dx = 0;
        *dy = 0;
    }
    *dx += gyro_delta(gyro.x, track->scale_x);
    *dy += gyro_delta(gyro.y, track->scale_y);
}

static inline void profile_stick(int16_t *dx, int16_t *dy, const MotionBinding *binding)
{
    if (read_stick(dx, dy, false)) {
        *dx = stick_delta(*dx, binding->curve_x);
        store_curve_y(dy, stick_delta(*dy, binding->curve_y));
    } else {
        *dx = 0;
        *dy = 0;
    }
}

static inline void bound_motion(int16_t *dx, int16_t *dy, int16_t rate,
                                const MotionBinding *binding)
{
    /* A priority binding adds its curve bytes as offsets. An ordinary
     * binding uses them as gains on the selected stick. */
    if (binding->type == MAP_MOTION_PRIORITY) {
        *dx = 0;
        *dy = 0;
        const MappingState *state = &controller.mapping;
        if (__builtin_expect(startup.mapping.axes[STICK_RIGHT].type == MAP_MOTION, true) &&
            state->activity[STICK_RIGHT] > 0)
            axis_movement(dx, dy, STICK_RIGHT, state->activity[STICK_RIGHT]);
        if (startup.mapping.axes[STICK_VIRTUAL].type == MAP_MOTION &&
            state->activity[STICK_VIRTUAL] > 0)
            axis_movement(dx, dy, STICK_VIRTUAL, state->activity[STICK_VIRTUAL]);
        *dx += (int8_t)binding->curve_x;
        *dy += (int8_t)binding->curve_y;
    } else {
        profile_stick(dx, dy, binding);
    }
    *dx += scaled_gyro(rate, binding->scale_x);
}

static const MotionBinding *select_motion(int16_t *dx, int16_t *dy, int16_t rate)
{
    const MappingState *state = &controller.mapping;
    bool locked = state->anchor.locked == 1;
    bool toggle = state->toggle == 1;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned index = state->priority[i];
        if (index >= MOTION_BINDINGS)
            continue;
        if (locked && startup.mapping.motion[index].source == 13)
            continue;
        /* The latch bypasses the source lookup. Otherwise the binding
         * may have changed while the source was being checked. */
        if (toggle && startup.mapping.motion[index].type == MAP_TOGGLE) {
            const MotionBinding *binding = &startup.mapping.motion[index];
            profile_stick(dx, dy, binding);
            /* The latch narrows the gain before adding it to the stick delta. */
            int16_t gain = gyro_delta(rate, binding->scale_x);
            __asm__("" : "+r"(gain));
            *dx += gain;
            return binding;
        }
        const MotionBinding *binding = &startup.mapping.motion[index];
        if (mapping_active(binding->source) == 1) {
            bound_motion(dx, dy, rate, binding);
            return binding;
        }
    }
    return NULL;
}

static bool stick_suppressed(bool active)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_RIGHT_AXIS && (track->duration & 2))
            return true;
    }
    /* The ownership decision tests the low byte of the combined flags. */
    register unsigned held __asm__("r4") = active;
    unsigned suppressed = controller.mapping.anchor.locked | held;
    __asm__("" : "+r"(suppressed) : "r"(held));
    return (uint8_t)suppressed != 0;
}

static unsigned open_motion(unsigned x, unsigned y)
{
    MappingState *state = &controller.mapping;
    /* Carry the reload value and horizontal origin through the free-track scan. */
    register unsigned ticks __asm__("r1") = 10;
    register unsigned origin __asm__("r10") = x;
    __asm__("" : "+r"(ticks) : "r"(origin));
    if (!state->motion_cooldown) {
        unsigned i = track_available();
        if (i < TRACK_COUNT) {
            MotionTrack *track = &controller.tracks[i];
            /* The scan cursor points to the last field cleared below. */
            __asm__("" : : "r"(&track->delay));
            track->active = 0;
            track->type = MAP_MOTION;
            track->source = MOTION_SOURCE;
            track->x = (uint8_t)origin * TRACK_SCALE;
            track->y = (uint8_t)y * TRACK_SCALE;
            track->target_x = track->x;
            track->target_y = track->y;
            track->scale_x = 0;
            track->scale_y = 0;
            track->ticks = 0;
            track->delay = 0;
            state->motion_cooldown = 3;
        }
    }
    return ticks;
}

static void finish_held(uint8_t cooldown, int16_t dx, int16_t dy)
{
    MappingState *state = &controller.mapping;
    state->held_cooldown = cooldown - 1;
    state->motion_cooldown = 0;
    state->motion_ticks = 0;
    state->motion_dx = dx;
    state->motion_dy = dy;
}

void mapping_motion(void)
{
    MappingState *state = &controller.mapping;
    /* Read both axes before publishing either one. The movement uses
     * this sample even if the published pair changes in the meantime. */
    const FlashplayInput *input = &controller.flashplay_input;
    Movement gyro = {input->gyro_x, input->gyro_y};
    state->gyro_x = gyro.x;
    state->gyro_y = gyro.y;
    /* The held, bound and direct inputs all use the same two coordinates.
     * A later active stick replaces the previous curve result. */
    int16_t dx = 0, dy = 0;
    uint8_t held;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_MOTION_PRIORITY || track->type == MAP_MOTION) {
            state->motion_cooldown = 2;
            break;
        }
        if (track->type == MAP_MOTION_HELD) {
            held = HELD_TICKS;
            state->held_cooldown = held;
            if (mapping_active(track->source) != 1) {
                /* A released source consumes the first tick immediately.
                 * A held one reloads its timer after the curve instead. */
                goto consume_held;
            }
            held_motion(&dx, &dy, gyro, track);
            break;
        }
    }
    held = state->held_cooldown;
consume_held:
    if (held) {
        finish_held(held, dx, dy);
        return;
    }
    if (state->motion_cooldown)
        state->motion_cooldown--;

    /* The ordinary bindings reuse the held movement's scratch pair. */
    dx = 0;
    dy = 0;
    /* Only an accepted sample replaces the published movement. */
    Movement movement = {0, 0};
    uint8_t x = 0, y = 0;
    const MotionBinding *binding = select_motion(&dx, &dy, gyro.x);
    bool active = binding != NULL;
    if (binding) {
        dy += gyro_delta(gyro.y, binding->scale_y);
        movement.x = dx;
        movement.y = dy;
        /* Read the contact origin in Y, X order after the curve. */
        const volatile MotionBinding *origin = binding;
        __asm__("" : : "r"(&origin->x));
        y = origin->y;
        x = origin->x;
    }
    /* Recheck right-stick ownership after the selected binding runs. */
    if (__builtin_expect(!stick_suppressed(active), false)) {
        active = false;
        if (startup.mapping.axes[STICK_LEFT].type == MAP_MOTION &&
            state->activity[STICK_LEFT] > 0) {
            axis_movement(&dx, &dy, STICK_LEFT, state->activity[STICK_LEFT]);
            x = startup.mapping.axes[STICK_LEFT].x;
            y = startup.mapping.axes[STICK_LEFT].y;
            active = true;
            movement.x = dx;
            movement.y = dy;
        }
        if (startup.mapping.axes[STICK_RIGHT].type == MAP_MOTION &&
            state->activity[STICK_RIGHT] > 0) {
            axis_movement(&dx, &dy, STICK_RIGHT, state->activity[STICK_RIGHT]);
            x = startup.mapping.axes[STICK_RIGHT].x;
            y = startup.mapping.axes[STICK_RIGHT].y;
            active = true;
            movement.x = dx;
            movement.y = dy;
        }
    }
    /* The delta is visible before contact allocation and timer updates. */
    state->motion_dx = movement.x;
    state->motion_dy = movement.y;
    unsigned count;
    if (active)
        count = open_motion(x, y);
    else {
        unsigned ticks = state->motion_ticks;
        if (!ticks)
            return;
        count = ticks - 1;
    }
    state->motion_ticks = count;
}
