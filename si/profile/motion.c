#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

enum { STICK_SCALE = 80, GYRO_SCALE = 48 };

typedef struct {
    int x, y;
} Movement;

static Movement curved_stick(unsigned axis)
{
    const MappingState *state = &controller.mapping;
    int16_t x = state->filtered_x[axis], y = state->filtered_y[axis];
    axis_curve(&x, &y, state->activity[axis]);
    return (Movement){x, y};
}

/* The curve uses a snapshot of the stick. Apply the current profile gains
 * only once the curve has finished. */
static void scale_stick(Movement *movement, int8_t x, int8_t y)
{
    movement->x = movement->x * x / STICK_SCALE;
    movement->y = movement->y * y / STICK_SCALE;
}

static Movement axis_movement(unsigned axis)
{
    Movement movement = curved_stick(axis);
    const AxisBinding *binding = &mapping.axes[axis];
    scale_stick(&movement, binding->scale_x, binding->scale_y);
    return movement;
}

static void add_gyro(Movement *movement, Movement gyro, int8_t scale_x, int8_t scale_y)
{
    movement->x += gyro.x * scale_x / GYRO_SCALE;
    movement->y += gyro.y * scale_y / GYRO_SCALE;
}

static bool available(unsigned axis)
{
    const AxisBinding *binding = &mapping.axes[axis];
    return controller.mapping.activity[axis] > 0 &&
           (binding->type != MAP_DIRECTION || binding->threshold);
}

static void held_motion(Movement *movement, Movement gyro, const MotionTrack *track)
{
    if (!mapping_active(track->source))
        return;
    const AxisBinding *right = &mapping.axes[1];
    /* While held, a nonzero threshold selects the right stick even at rest. */
    if ((controller.mapping.activity[1] > 0 && right->type != MAP_DIRECTION) || right->threshold) {
        *movement = curved_stick(1);
        scale_stick(movement, track->curve_x, track->curve_y);
    } else if (available(2)) {
        *movement = curved_stick(2);
        scale_stick(movement, track->curve_x, track->curve_y);
    }
    add_gyro(movement, gyro, track->scale_x, track->scale_y);
}

static const MotionBinding *selected_binding(void)
{
    const MappingState *state = &controller.mapping;
    bool toggle = state->toggle == 1;
    bool locked = state->anchor.locked == 1;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned index = state->priority[i];
        if (index >= MOTION_BINDINGS)
            continue;
        const MotionBinding *binding = &mapping.motion[index];
        if (locked && binding->source == 13)
            continue;
        if (toggle && binding->type == MAP_TOGGLE)
            return binding;
        if (mapping_active(binding->source))
            return binding;
    }
    return NULL;
}

static void bound_motion(Movement *movement, Movement gyro, const MotionBinding *binding)
{
    if (binding->type == MAP_MOTION_PRIORITY) {
        for (unsigned i = 1; i < AXIS_BINDINGS; i++) {
            const AxisBinding *axis = &mapping.axes[i];
            if (axis->type == MAP_MOTION && controller.mapping.activity[i] > 0)
                *movement = axis_movement(i);
        }
        movement->x += (int8_t)binding->curve_x;
        movement->y += (int8_t)binding->curve_y;
    } else if (available(1)) {
        *movement = curved_stick(1);
        scale_stick(movement, binding->curve_x, binding->curve_y);
    } else if (available(2)) {
        *movement = curved_stick(2);
        scale_stick(movement, binding->curve_x, binding->curve_y);
    }
    add_gyro(movement, gyro, binding->scale_x, binding->scale_y);
}

static bool stick_suppressed(void)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        if (track->type == MAP_RIGHT_AXIS && (track->duration & 2))
            return true;
    }
    return controller.mapping.anchor.locked != 0;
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
            state->held_cooldown = 2;
            held_motion(&movement, gyro, track);
            break;
        }
    }
    if (state->held_cooldown) {
        state->held_cooldown--;
        state->motion_cooldown = 0;
        state->motion_ticks = 0;
        state->motion_dx = movement.x;
        state->motion_dy = movement.y;
        return;
    }
    if (state->motion_cooldown)
        state->motion_cooldown--;

    unsigned x = 0, y = 0;
    const MotionBinding *binding = selected_binding();
    bool active = binding != NULL;
    if (binding) {
        bound_motion(&movement, gyro, binding);
        x = binding->x;
        y = binding->y;
    } else if (!stick_suppressed()) {
        for (unsigned i = 0; i < 2; i++) {
            const AxisBinding *axis = &mapping.axes[i];
            if (axis->type == MAP_MOTION && state->activity[i] > 0) {
                movement = axis_movement(i);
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
