#include "apps/gamepad/profile/controls.h"
#include "apps/gamepad/include/buttons.h"
#include "apps/gamepad/profile/action.h"
#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/report.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/start.h"
#include "apps/gamepad/profile/track.h"

enum {
    CHORD_WINDOW = 3,
    DIRECTION_ACTIVITY = 81,
    DIRECT_TICKS = 2,
    LEFT_BLOCK_TICKS = 7,
    FOLLOW_COOLDOWN = 3,
    FOLLOW_TICKS = 5,
    AXIS_MIDDLE = 128
};

static inline void release_chord(Mapper *mapper, Chord *chord, unsigned held)
{
    /* Do not generate a fresh press for the surviving key. */
    chord->active = 0;
    mapper->state.buttons |= 1u << held;
}

static inline bool chord_released(Mapper *mapper, Chord *chord, uint8_t first_hold, unsigned first,
                                  unsigned second)
{
    if (!first_hold)
        release_chord(mapper, chord, second);
    else if (!mapper->hold_ticks[second])
        release_chord(mapper, chord, first);
    else
        return false;
    return true;
}

static inline uint32_t chord_buttons(Mapper *mapper, Mapping *mapping, uint32_t buttons,
                                     uint8_t source, Chord *chord)
{
    uint8_t first_key = chord->first;
    unsigned first = first_key & ~KEEP_BUTTON;
    if (first >= BUTTON_SOURCES)
        return buttons;
    /* The pass-through flag is the sign of the second byte. */
    int8_t second_key = (int8_t)chord->second;
    unsigned second = (unsigned)second_key & (KEEP_BUTTON - 1);
    if (second >= BUTTON_SOURCES)
        return buttons;

    /* Profile indexing can reset both tables. Sample the first hold
     * counter before the chord latch. A press refreshes either the
     * counter or the latch according to the pass-through bits. */
    const volatile uint8_t *key = &mapper->hold_ticks[first];
    uint8_t first_hold = *key;
    uint8_t active = ((const volatile Chord *)chord)->active;

    /* Withhold both keys for the three-tick window unless one passes through. */
    if (!((first_key | second_key) & KEEP_BUTTON)) {
        if (active) {
            if (chord_released(mapper, chord, first_hold, first, second))
                return buttons;
            buttons &= ~(1u << first);
            return buttons & ~(1u << second);
        }
        if (first_hold && mapper->hold_ticks[second]) {
            chord->active = 1;
            mapping_press(mapper, mapping, source);
            first_hold = *key;
        }
        if (first_hold <= CHORD_WINDOW)
            buttons &= ~(1u << first);
        if (mapper->hold_ticks[second] <= CHORD_WINDOW)
            buttons &= ~(1u << second);
        return buttons;
    }

    if (active) {
        if (chord_released(mapper, chord, first_hold, first, second))
            return buttons;
    } else {
        if (!first_hold || !mapper->hold_ticks[second])
            return buttons;
        chord->active = 1;
        mapping_press(mapper, mapping, source);
        active = ((const volatile Chord *)chord)->active;
    }
    if (active == 1) {
        if (!(first_key & KEEP_BUTTON))
            buttons &= ~(1u << first);
        if (!(second_key & KEEP_BUTTON))
            buttons &= ~(1u << second);
    }
    return buttons;
}

static inline void buttons_update(Mapper *mapper, Mapping *mapping, uint32_t buttons)
{
    MappingState *state = &mapper->state;
    for (unsigned i = 0; i < BUTTON_SOURCES; i++) {
        uint8_t *held = &mapper->hold_ticks[i];
        if (!(buttons & (1u << i)))
            *held = 0;
        else if (*held <= CHORD_WINDOW)
            (*held)++;
    }
    unsigned source = BUTTON_SOURCES;
    for (size_t i = 0; i < sizeof mapper->chords / sizeof(Chord); i++)
        buttons = chord_buttons(mapper, mapping, buttons, source++, (Chord *)&mapper->chords + i);

    for (unsigned key = 0; key < BUTTON_SOURCES; key++) {
        uint8_t source = key;
        uint32_t bit = 1u << key;
        if (!(buttons & bit) || (state->buttons & bit))
            continue;
        if (key == RT && state->anchor.locked == 1)
            continue;
        if (source == SELECT_BUTTON || source == LS)
            state->direct_ticks = DIRECT_TICKS;
        mapping_press(mapper, mapping, source);
    }
    state->buttons = buttons;
}

static inline bool blocks_follow(Mapper *mapper, unsigned axis)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &mapper->tracks[i];
        uint8_t type = track->type;
        if (((axis == STICK_LEFT && type == MAP_LEFT_AXIS) ||
             (axis == STICK_RIGHT && type == MAP_RIGHT_AXIS) || type == MAP_AXIS_SWITCH) &&
            (track->duration & AXIS_EXCLUSIVE))
            return true;
        if (axis == STICK_LEFT && type >= MAP_SEQUENCE && type <= MAP_SEQUENCE_HELD) {
            unsigned step = track->step;
            if (step != STEP_LEFT_REVERSE_EXCLUSIVE) {
                if (step != STEP_LEFT_EXCLUSIVE)
                    continue;
            }
            if (track->active == 1)
                return true;
        }
    }
    return false;
}

/* Follow and ease both return true when the current hold must decay.
 * Starting or blocking a track updates the timer directly. */
static inline bool follow_axis(Mapper *mapper, Mapping *mapping, unsigned axis)
{
    MappingState *state = &mapper->state;
    uint8_t *cooldown = &state->cooldown[axis], *ticks = &state->active_ticks[axis];
    bool blocked = blocks_follow(mapper, axis);
    /* The frame which arms the hold also consumes its first tick. */
    if (!axis && blocked)
        state->left_block = LEFT_BLOCK_TICKS;
    if ((!axis && state->left_block) || (axis && blocked)) {
        if (!axis)
            state->left_block--;
        *ticks = 0;
        *cooldown = 0;
        return false;
    }
    if (*cooldown)
        (*cooldown)--;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &mapper->tracks[i];
        if (track->source == AXIS_SOURCE + axis && track->type == MAP_FOLLOW)
            *cooldown = FOLLOW_COOLDOWN;
    }
    if (state->activity[axis] > 0) {
        if (!*cooldown)
            track_start_axis(mapper, mapping, AXIS_SOURCE + axis);
        *ticks = FOLLOW_TICKS;
        return false;
    }
    return true;
}

static inline uint8_t press_direction(Mapper *mapper, Mapping *mapping, uint8_t previous,
                                      unsigned bit)
{
    uint8_t mask = 1u << bit;
    if (previous != mask)
        mapping_press(mapper, mapping, (int)(RIGHT_DIRECTIONS + bit));
    return mask;
}

static inline void direction_buttons(Mapper *mapper, Mapping *mapping, unsigned axis)
{
    const MappingState *state = &mapper->state;
    /* The right stick owns sources 64..67, the left 68..71. */
    unsigned group = 1 - axis;
    uint8_t *last = &mapper->axis_directions[group];
    if (state->activity[axis] < DIRECTION_ACTIVITY) {
        *(volatile uint8_t *)last = 0;
        return;
    }
    uint8_t direction = axis_direction(state->filtered_x[axis], state->filtered_y[axis]);
    uint8_t mask;
    switch (direction) {
        case AXIS_UP:
            mask = press_direction(mapper, mapping, *last, AXIS_DIRECTIONS * group + AXIS_UP);
            break;
        case AXIS_RIGHT:
            mask = press_direction(mapper, mapping, *last, AXIS_DIRECTIONS * group + AXIS_RIGHT);
            break;
        case AXIS_DOWN:
            mask = press_direction(mapper, mapping, *last, AXIS_DIRECTIONS * group + AXIS_DOWN);
            break;
        case AXIS_LEFT:
            mask = press_direction(mapper, mapping, *last, AXIS_DIRECTIONS * group + AXIS_LEFT);
            break;
        default:
            mask = 0;
            break;
    }
    *last = mask;
}

static inline bool ease_right(Mapper *mapper, Mapping *mapping, uint8_t moving)
{
    /* A held stick and a running track independently inhibit the start.
     * Keep the previous activity byte until after scanning all tracks. */
    uint8_t active = 0;
    MappingState *state = &mapper->state;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned type = mapper->tracks[i].type;
        if (type >= MAP_RIGHT_AXIS && type <= MAP_PAN)
            active = 1;
    }
    if (!(moving | active) && state->activity[STICK_RIGHT] > 0)
        track_start_axis(mapper, mapping, AXIS_SOURCE + STICK_RIGHT);
    if (state->activity[STICK_RIGHT] > 0) {
        state->active_ticks[STICK_RIGHT] = 1;
        return false;
    }
    return true;
}

void mapping_controls(Mapper *mapper, Mapping *mapping, FlashplayState *flashplay)
{
    const FlashplayInput *input = &flashplay->input;
    MappingState *state = &mapper->state;
    uint32_t buttons = input->buttons;
    mapper->touch_alternate++;
    state->use_bank = 0;
    buttons_update(mapper, mapping, buttons);

    /* Both sticks belong to the same sample. Capture all four coordinates
     * before either normalization overwrites the raw axis values. */
    uint8_t moving = state->activity[STICK_RIGHT];
    state->x[STICK_LEFT] = (int8_t)(input->axes[0] - AXIS_MIDDLE);
    state->y[STICK_LEFT] = (int8_t)(input->axes[1] - AXIS_MIDDLE);
    state->x[STICK_RIGHT] = (int8_t)(input->axes[2] - AXIS_MIDDLE);
    state->y[STICK_RIGHT] = (int8_t)(input->axes[3] - AXIS_MIDDLE);
    axis_normalize(mapper, STICK_LEFT);
    axis_normalize(mapper, STICK_RIGHT);

    state->x[STICK_VIRTUAL] = 0;
    state->y[STICK_VIRTUAL] = 0;
    state->magnitude[STICK_VIRTUAL] = 0;
    state->filtered_x[STICK_VIRTUAL] = 0;
    state->filtered_y[STICK_VIRTUAL] = 0;
    state->activity[STICK_VIRTUAL] = 0;
    /* The left stick can follow or emit direction buttons. Only the
     * right stick uses the previous sample to start an easing track. */
    switch (mapping->axes[STICK_LEFT].type) {
        case MAP_DIRECTION:
            direction_buttons(mapper, mapping, STICK_LEFT);
            break;
        case MAP_FOLLOW:
            if (follow_axis(mapper, mapping, STICK_LEFT) && state->active_ticks[STICK_LEFT])
                state->active_ticks[STICK_LEFT]--;
            break;
        default:
            break;
    }
    /* The right stick has a single countdown for follow and ease. */
    bool decay = false;
    switch (mapping->axes[STICK_RIGHT].type) {
        case MAP_DIRECTION:
            direction_buttons(mapper, mapping, STICK_RIGHT);
            break;
        case MAP_EASE:
            decay = ease_right(mapper, mapping, moving);
            break;
        case MAP_FOLLOW:
            decay = follow_axis(mapper, mapping, STICK_RIGHT);
            break;
        default:
            break;
    }
    if (decay && state->active_ticks[STICK_RIGHT])
        state->active_ticks[STICK_RIGHT]--;
}
