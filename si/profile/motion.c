#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

enum { STICK_SCALE = 80, GYRO_SCALE = 48, HELD_TICKS = 2 };

typedef struct {
    int16_t x, y;
} Movement;

static inline Movement curved_stick(unsigned axis, int8_t activity)
{
    const MappingState *state = &controller.mapping;
    Movement stick = {state->filtered_x[axis], state->filtered_y[axis]};
    axis_curve(&stick.x, &stick.y, activity);
    return stick;
}

/* The curve uses a snapshot of the stick. Apply the current profile gains
 * only once the curve has finished. */
static inline Movement axis_movement(unsigned axis, int8_t activity)
{
    Movement movement = curved_stick(axis, activity);
    const AxisBinding *binding = &mapping.axes[axis];
    movement.x = movement.x * (int8_t)binding->scale_x / STICK_SCALE;
    movement.y = movement.y * (int8_t)binding->scale_y / STICK_SCALE;
    return movement;
}

static inline bool read_stick(Movement *out, bool held)
{
    const MappingState *state = &controller.mapping;
    const AxisBinding *right = &mapping.axes[1];
    /* A threshold on a held track can select the right stick at rest. */
    bool use_right;
    if (held)
        use_right = (right->type != MAP_DIRECTION && state->activity[1] > 0) || right->threshold;
    else
        use_right = state->activity[1] > 0 && (right->type != MAP_DIRECTION || right->threshold);
    if (use_right) {
        *out = curved_stick(1, state->activity[1]);
        return true;
    }
    const AxisBinding *auxiliary = &mapping.axes[2];
    int8_t activity = state->activity[2];
    if (activity <= 0 || (auxiliary->type == MAP_DIRECTION && !auxiliary->threshold))
        return false;
    *out = curved_stick(2, activity);
    return true;
}

static void held_motion(Movement *movement, Movement gyro, const MotionTrack *track)
{
    if (read_stick(movement, true)) {
        movement->x = movement->x * track->curve_x / STICK_SCALE;
        movement->y = movement->y * track->curve_y / STICK_SCALE;
    }
    movement->x += gyro.x * (int8_t)track->scale_x / GYRO_SCALE;
    movement->y += gyro.y * (int8_t)track->scale_y / GYRO_SCALE;
}

static inline void bound_motion(Movement *movement, Movement gyro, const MotionBinding *binding,
                                bool priority)
{
    if (priority) {
        for (unsigned i = 1; i < AXIS_BINDINGS; i++) {
            const AxisBinding *axis = &mapping.axes[i];
            if (axis->type == MAP_MOTION && controller.mapping.activity[i] > 0)
                *movement = axis_movement(i, controller.mapping.activity[i]);
        }
        movement->x += (int8_t)binding->curve_x;
        movement->y += (int8_t)binding->curve_y;
    } else if (read_stick(movement, false)) {
        movement->x = movement->x * (int8_t)binding->curve_x / STICK_SCALE;
        movement->y = movement->y * (int8_t)binding->curve_y / STICK_SCALE;
    }
    movement->x += gyro.x * (int8_t)binding->scale_x / GYRO_SCALE;
    movement->y += gyro.y * (int8_t)binding->scale_y / GYRO_SCALE;
}

static const MotionBinding *select_motion(Movement *movement, Movement gyro)
{
    const MappingState *state = &controller.mapping;
    bool locked = state->anchor.locked == 1;
    bool toggle = state->toggle == 1;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned index = state->priority[i];
        if (index >= MOTION_BINDINGS)
            continue;
        const MotionBinding *binding = &mapping.motion[index];
        if (locked && binding->source == 13)
            continue;
        /* The latch bypasses the source lookup. Otherwise the binding
         * may have changed while the source was being checked. */
        if (toggle && binding->type == MAP_TOGGLE) {
            bound_motion(movement, gyro, binding, false);
            return binding;
        }
        if (mapping_active(binding->source) == 1) {
            bound_motion(movement, gyro, binding, binding->type == MAP_MOTION_PRIORITY);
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
    return controller.mapping.anchor.locked || active;
}

static void open_motion(unsigned x, unsigned y)
{
    MappingState *state = &controller.mapping;
    if (!state->motion_cooldown) {
        unsigned i = track_available();
        if (i < TRACK_COUNT) {
            MotionTrack *track = &controller.tracks[i];
            track->active = 0;
            track->type = MAP_MOTION;
            track->source = MOTION_SOURCE;
            track->x = x * TRACK_SCALE;
            track->y = y * TRACK_SCALE;
            track->target_x = track->x;
            track->target_y = track->y;
            track->scale_x = 0;
            track->scale_y = 0;
            track->ticks = 0;
            track->delay = 0;
            state->motion_cooldown = 3;
        }
    }
    state->motion_ticks = 10;
}

static void finish_held(uint8_t cooldown, Movement movement)
{
    MappingState *state = &controller.mapping;
    state->held_cooldown = cooldown - 1;
    state->motion_cooldown = 0;
    state->motion_ticks = 0;
    state->motion_dx = movement.x;
    state->motion_dy = movement.y;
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
    Movement movement = {0, 0};
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_MOTION_PRIORITY || track->type == MAP_MOTION) {
            state->motion_cooldown = 2;
            break;
        }
        if (track->type == MAP_MOTION_HELD) {
            state->held_cooldown = HELD_TICKS;
            if (mapping_active(track->source) != 1) {
                /* A released source consumes the first tick immediately.
                 * A held one reloads its timer after the curve instead. */
                finish_held(HELD_TICKS, movement);
                return;
            }
            held_motion(&movement, gyro, track);
            break;
        }
    }
    if (state->held_cooldown) {
        finish_held(state->held_cooldown, movement);
        return;
    }
    if (state->motion_cooldown)
        state->motion_cooldown--;

    unsigned x = 0, y = 0;
    const MotionBinding *binding = select_motion(&movement, gyro);
    bool active = binding != NULL;
    if (binding) {
        x = binding->x;
        y = binding->y;
    }
    /* Recheck right-stick ownership after the selected binding runs. */
    if (!stick_suppressed(active)) {
        for (unsigned i = 0; i < 2; i++) {
            const AxisBinding *axis = &mapping.axes[i];
            if (axis->type == MAP_MOTION && state->activity[i] > 0) {
                movement = axis_movement(i, state->activity[i]);
                x = axis->x;
                y = axis->y;
                active = true;
            }
        }
    }
    /* The delta is visible before contact allocation and timer updates. */
    state->motion_dx = movement.x;
    state->motion_dy = movement.y;
    if (active)
        open_motion(x, y);
    else if (state->motion_ticks)
        state->motion_ticks--;
}
