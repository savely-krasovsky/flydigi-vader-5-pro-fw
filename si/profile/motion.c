#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

enum { STICK_SCALE = 80, GYRO_SCALE = 48 };

typedef struct {
    int x, y;
} Movement;

static Movement stick(unsigned axis, int8_t scale_x, int8_t scale_y)
{
    const MappingState *state = &controller.mapping;
    int16_t x = state->filtered_x[axis], y = state->filtered_y[axis];
    axis_curve(&x, &y, state->activity[axis]);
    return (Movement){x * scale_x / STICK_SCALE, y * scale_y / STICK_SCALE};
}

static void add_gyro(Movement *movement, int8_t scale_x, int8_t scale_y)
{
    movement->x += controller.mapping.gyro_x * scale_x / GYRO_SCALE;
    movement->y += controller.mapping.gyro_y * scale_y / GYRO_SCALE;
}

static bool available(unsigned axis)
{
    const AxisBinding *binding = &mapping.axes[axis];
    return controller.mapping.activity[axis] > 0 &&
           (binding->type != MAP_DIRECTION || binding->threshold);
}

static void held_motion(Movement *movement, const MotionTrack *track)
{
    if (!mapping_active((int8_t)track->source))
        return;
    const AxisBinding *right = &mapping.axes[1];
    /* While held, a nonzero threshold selects the right stick even at rest. */
    if ((controller.mapping.activity[1] > 0 && right->type != MAP_DIRECTION) || right->threshold)
        *movement = stick(1, track->curve_x, track->curve_y);
    else if (available(2))
        *movement = stick(2, track->curve_x, track->curve_y);
    add_gyro(movement, track->scale_x, track->scale_y);
}

static const MotionBinding *selected_binding(void)
{
    const MappingState *state = &controller.mapping;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned index = state->priority[i];
        if (index >= MOTION_BINDINGS)
            continue;
        const MotionBinding *binding = &mapping.motion[index];
        if (state->anchor.locked == 1 && binding->source == 13)
            continue;
        if (state->toggle == 1 && binding->type == MAP_TOGGLE)
            return binding;
        if (mapping_active((int8_t)binding->source))
            return binding;
    }
    return NULL;
}

static void bound_motion(Movement *movement, const MotionBinding *binding)
{
    if (binding->type == MAP_MOTION_PRIORITY) {
        for (unsigned i = 1; i < AXIS_BINDINGS; i++) {
            const AxisBinding *axis = &mapping.axes[i];
            if (axis->type == MAP_MOTION && controller.mapping.activity[i] > 0)
                *movement = stick(i, axis->scale_x, axis->scale_y);
        }
        movement->x += (int8_t)binding->curve_x;
        movement->y += (int8_t)binding->curve_y;
    } else if (available(1)) {
        *movement = stick(1, binding->curve_x, binding->curve_y);
    } else if (available(2)) {
        *movement = stick(2, binding->curve_x, binding->curve_y);
    }
    add_gyro(movement, binding->scale_x, binding->scale_y);
}

static bool stick_suppressed(void)
{
    if (controller.mapping.anchor.locked)
        return true;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_RIGHT_AXIS && (track->duration & 2))
            return true;
    }
    return false;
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
            track->x = track->target_x = x * TRACK_SCALE;
            track->y = track->target_y = y * TRACK_SCALE;
            track->scale_x = track->scale_y = 0;
            track->ticks = track->delay = 0;
            state->motion_cooldown = 3;
        }
    }
    state->motion_ticks = 10;
}

void mapping_motion(void)
{
    MappingState *state = &controller.mapping;
    state->gyro_x = controller.flashplay_input.gyro_x;
    state->gyro_y = controller.flashplay_input.gyro_y;
    Movement movement = {0, 0};
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_MOTION_PRIORITY || track->type == MAP_MOTION) {
            state->motion_cooldown = 2;
            break;
        }
        if (track->type == MAP_MOTION_HELD) {
            state->held_cooldown = 2;
            held_motion(&movement, track);
            break;
        }
    }
    if (state->held_cooldown) {
        state->held_cooldown--;
        state->motion_cooldown = state->motion_ticks = 0;
    } else {
        if (state->motion_cooldown)
            state->motion_cooldown--;
        const MotionBinding *binding = selected_binding();
        if (binding) {
            bound_motion(&movement, binding);
            open_motion(binding->x, binding->y);
        } else {
            const AxisBinding *selected = NULL;
            if (!stick_suppressed()) {
                for (unsigned i = 0; i < 2; i++) {
                    const AxisBinding *axis = &mapping.axes[i];
                    if (axis->type == MAP_MOTION && state->activity[i] > 0) {
                        movement = stick(i, axis->scale_x, axis->scale_y);
                        selected = axis;
                    }
                }
            }
            if (selected)
                open_motion(selected->x, selected->y);
            else if (state->motion_ticks)
                state->motion_ticks--;
        }
    }
    state->motion_dx = movement.x;
    state->motion_dy = movement.y;
}
