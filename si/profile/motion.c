#include "profile/motion.h"
#include "driver/buttons.h"
#include "profile/axis.h"
#include "profile/flashplay_state.h"
#include "profile/mapper.h"
#include "profile/mapping.h"
#include "profile/report.h"
#include "profile/track.h"

enum {
    HELD_TICKS = 2,
    BOUND_COOLDOWN = 2,
    CONTACT_COOLDOWN = 3,
    MOTION_TICKS = 10,
    LOCKED_SOURCE = RT /* The trigger that presses the locked anchor. */
};

typedef struct {
    int16_t x, y;
} Movement;

/* The gains are signed bytes of the profile. */
static int16_t stick_delta(int16_t position, uint8_t gain)
{
    return (int16_t)(position * (int8_t)gain / STICK_DIVISOR);
}

static int scaled_gyro(int16_t rate, uint8_t gain)
{
    return rate * (int8_t)gain / GYRO_DIVISOR;
}

static int16_t gyro_delta(int16_t rate, uint8_t gain)
{
    return (int16_t)scaled_gyro(rate, gain);
}

static inline void curved_stick(int16_t *dx, int16_t *dy, unsigned axis, int8_t activity)
{
    const MappingState *state = &mapper.state;
    *dx = (int16_t)state->filtered_x[axis];
    *dy = (int16_t)state->filtered_y[axis];
    axis_curve(dx, dy, activity);
}

/* The stick is sampled before the curve. Its gains can change during the call. */
static inline void axis_movement(int16_t *dx, int16_t *dy, unsigned axis, int8_t activity)
{
    curved_stick(dx, dy, axis, activity);
    const AxisBinding *binding = &mapping.axes[axis];
    *dx = stick_delta(*dx, binding->scale_x);
    *dy = stick_delta(*dy, binding->scale_y);
}

static inline bool read_stick(int16_t *dx, int16_t *dy, bool held)
{
    const MappingState *state = &mapper.state;
    const AxisBinding *right = &mapping.axes[STICK_RIGHT];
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
    const AxisBinding *auxiliary = &mapping.axes[STICK_VIRTUAL];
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
        *dx = stick_delta(*dx, (uint8_t)track->curve_x);
        store_curve_y(dy, stick_delta(*dy, (uint8_t)track->curve_y));
    } else {
        *dx = 0;
        *dy = 0;
    }
    *dx = (int16_t)(*dx + gyro_delta(gyro.x, track->scale_x));
    *dy = (int16_t)(*dy + gyro_delta(gyro.y, track->scale_y));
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
        const MappingState *state = &mapper.state;
        if (mapping.axes[STICK_RIGHT].type == MAP_MOTION && state->activity[STICK_RIGHT] > 0)
            axis_movement(dx, dy, STICK_RIGHT, state->activity[STICK_RIGHT]);
        if (mapping.axes[STICK_VIRTUAL].type == MAP_MOTION && state->activity[STICK_VIRTUAL] > 0)
            axis_movement(dx, dy, STICK_VIRTUAL, state->activity[STICK_VIRTUAL]);
        *dx = (int16_t)(*dx + (int8_t)binding->curve_x);
        *dy = (int16_t)(*dy + (int8_t)binding->curve_y);
    } else {
        profile_stick(dx, dy, binding);
    }
    *dx = (int16_t)(*dx + scaled_gyro(rate, binding->scale_x));
}

static const MotionBinding *select_motion(int16_t *dx, int16_t *dy, int16_t rate)
{
    const MappingState *state = &mapper.state;
    bool locked = state->anchor.locked == 1;
    bool toggle = state->toggle == 1;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned index = (unsigned)state->priority[i];
        if (index >= MOTION_BINDINGS)
            continue;
        if (locked && mapping.motion[index].source == LOCKED_SOURCE)
            continue;
        /* The latch bypasses the source lookup. Otherwise the binding
         * may have changed while the source was being checked. */
        if (toggle && mapping.motion[index].type == MAP_TOGGLE) {
            const MotionBinding *binding = &mapping.motion[index];
            profile_stick(dx, dy, binding);
            *dx = (int16_t)(*dx + gyro_delta(rate, binding->scale_x));
            return binding;
        }
        const MotionBinding *binding = &mapping.motion[index];
        if (mapping_active((int8_t)binding->source) == 1) {
            bound_motion(dx, dy, rate, binding);
            return binding;
        }
    }
    return NULL;
}

static bool stick_suppressed(bool active)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &mapper.tracks[i];
        if (track->type == MAP_RIGHT_AXIS && (track->duration & AXIS_EXCLUSIVE))
            return true;
    }
    return mapper.state.anchor.locked || active;
}

static unsigned open_motion(unsigned x, unsigned y)
{
    MappingState *state = &mapper.state;
    if (!state->motion_cooldown) {
        unsigned i = track_available();
        if (i < TRACK_COUNT) {
            MotionTrack *track = &mapper.tracks[i];
            track->active = 0;
            track->type = MAP_MOTION;
            track->source = MOTION_SOURCE;
            track->x = (uint8_t)x * TRACK_SCALE;
            track->y = (uint8_t)y * TRACK_SCALE;
            track->target_x = track->x;
            track->target_y = track->y;
            track->scale_x = 0;
            track->scale_y = 0;
            track->ticks = 0;
            track->delay = 0;
            state->motion_cooldown = CONTACT_COOLDOWN;
        }
    }
    return MOTION_TICKS;
}

/* Returns the ticks left of a held motion. */
static uint8_t hold_motion(int16_t *dx, int16_t *dy, Movement gyro)
{
    MappingState *state = &mapper.state;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &mapper.tracks[i];
        if (track->type == MAP_MOTION_PRIORITY || track->type == MAP_MOTION) {
            state->motion_cooldown = BOUND_COOLDOWN;
            break;
        }
        if (track->type == MAP_MOTION_HELD) {
            state->held_cooldown = HELD_TICKS;
            /* A released source consumes the first tick immediately.
             * A held one reloads its timer after the curve instead. */
            if (mapping_active((int8_t)track->source) != 1)
                return HELD_TICKS;
            held_motion(dx, dy, gyro, track);
            break;
        }
    }
    return state->held_cooldown;
}

typedef struct {
    bool active;
    uint8_t x, y; /* Where the contact goes down. */
    Movement movement;
} Motion;

static void move_stick(Motion *motion, unsigned axis)
{
    const MappingState *state = &mapper.state;
    if (mapping.axes[axis].type != MAP_MOTION || state->activity[axis] <= 0)
        return;
    int16_t dx, dy;
    axis_movement(&dx, &dy, axis, state->activity[axis]);
    motion->x = mapping.axes[axis].x;
    motion->y = mapping.axes[axis].y;
    motion->active = true;
    motion->movement.x = dx;
    motion->movement.y = dy;
}

/* What the bindings and sticks make of a sample. */
static Motion read_motion(Movement gyro)
{
    int16_t dx = 0, dy = 0;
    Motion motion = {.active = false};
    const MotionBinding *binding = select_motion(&dx, &dy, gyro.x);
    if (binding) {
        dy = (int16_t)(dy + gyro_delta(gyro.y, binding->scale_y));
        motion.active = true;
        motion.movement.x = dx;
        motion.movement.y = dy;
        /* Read the contact origin in Y, X order after the curve. */
        const volatile MotionBinding *origin = binding;
        motion.y = origin->y;
        motion.x = origin->x;
    }
    /* Recheck right-stick ownership after the selected binding runs. */
    if (!stick_suppressed(motion.active)) {
        move_stick(&motion, STICK_LEFT);
        move_stick(&motion, STICK_RIGHT);
    }
    return motion;
}

static void finish_held(uint8_t cooldown, int16_t dx, int16_t dy)
{
    MappingState *state = &mapper.state;
    state->held_cooldown = cooldown - 1;
    state->motion_cooldown = 0;
    state->motion_ticks = 0;
    state->motion_dx = dx;
    state->motion_dy = dy;
}

void mapping_motion(void)
{
    MappingState *state = &mapper.state;
    /* Read both axes before publishing either one. The movement uses
     * this sample even if the published pair changes in the meantime. */
    const FlashplayInput *input = &flashplay_state.input;
    Movement gyro = {input->gyro_x, input->gyro_y};
    state->gyro_x = gyro.x;
    state->gyro_y = gyro.y;
    int16_t dx = 0, dy = 0;
    uint8_t held = hold_motion(&dx, &dy, gyro);
    if (held) {
        finish_held(held, dx, dy);
        return;
    }
    if (state->motion_cooldown)
        state->motion_cooldown--;

    Motion motion = read_motion(gyro);
    /* The delta is visible before contact allocation and timer updates. */
    state->motion_dx = motion.movement.x;
    state->motion_dy = motion.movement.y;
    if (motion.active)
        state->motion_ticks = open_motion(motion.x, motion.y);
    else if (state->motion_ticks)
        state->motion_ticks--;
}
