#include "driver/buttons.h"
#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"

enum { CHORD_WINDOW = 3, KEEP_BUTTON = 0x80 };

static inline void release_chord(Chord *chord, unsigned held)
{
    /* Do not generate a fresh press for the surviving key. */
    chord->active = 0;
    controller.mapping.buttons |= 1u << held;
}

static inline bool chord_released(Chord *chord, uint8_t first_hold, unsigned first, unsigned second)
{
    if (!first_hold)
        release_chord(chord, second);
    else if (!controller.hold_ticks[second])
        release_chord(chord, first);
    else
        return false;
    return true;
}

static inline uint32_t chord_buttons(uint32_t buttons, uint8_t source, Chord *chord)
{
    /* The cursor is relative to the end of the chord table. Keep its
     * second column available before checking the first key. */
    enum { CHORD_END = offsetof(Controller, chords) + sizeof controller.chords };
    __asm__("" : : "r"(CHORD_END + offsetof(Chord, second)));
    uint8_t first_key = chord->first;
    unsigned first = first_key & ~KEEP_BUTTON;
    if (__builtin_expect(first >= BUTTON_SOURCES, false))
        return buttons;
    /* Retain the pass-through flag as the sign of the second byte. */
    int8_t second_key = chord->second;
    __asm__("" : : "r"((int)second_key));
    unsigned second = second_key & 0x7f;
    if (__builtin_expect(second >= BUTTON_SOURCES, false))
        return buttons;

    /* Profile indexing can reset both tables. Sample the first hold
     * counter before the chord latch. A press refreshes either the
     * counter or the latch according to the pass-through bits. */
    const volatile uint8_t *key = controller_memory.bytes + first;
    uint8_t first_hold = key[offsetof(Controller, hold_ticks)];
    uint8_t active = ((const volatile Chord *)chord)->active;

    /* Withhold both keys for the three-tick window unless one passes through. */
    if (!((first_key | second_key) & KEEP_BUTTON)) {
        if (active) {
            if (chord_released(chord, first_hold, first, second))
                return buttons;
            buttons &= ~(1u << first);
            return buttons & ~(1u << second);
        }
        if (first_hold && controller.hold_ticks[second]) {
            chord->active = 1;
            mapping_press(source);
            /* Reuse the first row and reindex the second after the call. */
            __asm__("" : "+r"(key), "+r"(second));
            first_hold = key[offsetof(Controller, hold_ticks)];
        }
        if (first_hold <= CHORD_WINDOW)
            buttons &= ~(1u << first);
        if (controller.hold_ticks[second] <= CHORD_WINDOW)
            buttons &= ~(1u << second);
        return buttons;
    }

    if (active) {
        if (chord_released(chord, first_hold, first, second))
            return buttons;
    } else {
        if (!first_hold || !controller.hold_ticks[second])
            return buttons;
        chord->active = 1;
        mapping_press(source);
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

static inline void buttons_update(uint32_t buttons)
{
    MappingState *state = &controller.mapping;
    for (unsigned i = 0; i < BUTTON_SOURCES; i++) {
        uint8_t *held = &controller.hold_ticks[i];
        if (!(buttons & (1u << i)))
            *held = 0;
        else if (*held <= CHORD_WINDOW)
            (*held)++;
    }
    /* Source numbers follow the raw buttons. The table cursor runs
     * from the first three-byte chord to the end of the array. The scan
     * increments a word but dispatches a byte source. */
    unsigned source = BUTTON_SOURCES;
    __asm__("" : "+r"(source));
    for (int offset = -(int)sizeof controller.chords; offset != 0;
         source++, offset += (int)sizeof(Chord)) {
        Chord *chord = (Chord *)((uint8_t *)&controller.chords + sizeof controller.chords + offset);
        buttons = chord_buttons(buttons, source, chord);
    }

    for (unsigned key = 0; key < BUTTON_SOURCES; key++) {
        uint8_t source = key;
        uint32_t bit = 1u << key;
        if (!(buttons & bit) || (state->buttons & bit))
            continue;
        if (key == RT && state->anchor.locked == 1)
            continue;
        if (source == SELECT_BUTTON || source == LS)
            state->direct_ticks = 2;
        mapping_press(source);
    }
    state->buttons = buttons;
}

static inline bool blocks_follow(unsigned axis)
{
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        const MotionTrack *track = &controller.tracks[i];
        uint8_t type = track->type;
        if (((axis == STICK_LEFT && type == MAP_LEFT_AXIS) ||
             (axis == STICK_RIGHT && type == MAP_RIGHT_AXIS) || type == MAP_AXIS_SWITCH) &&
            (track->duration & 2))
            return true;
        if (axis == STICK_LEFT && type >= MAP_SEQUENCE && type <= MAP_SEQUENCE_HELD) {
            unsigned step = track->step;
            if (step != STEP_LEFT_REVERSE_EXCLUSIVE) {
                /* Keep the step address live through the second exclusive test. */
                __asm__("" : : "r"(&track->step));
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
static inline __attribute__((always_inline)) bool follow_axis(unsigned axis)
{
    MappingState *state = &controller.mapping;
    uint8_t *cooldown = &state->cooldown[axis], *ticks = &state->active_ticks[axis];
    bool blocked = blocks_follow(axis);
    /* The frame which arms the hold also consumes its first tick. */
    if (!axis && blocked)
        state->left_block = 7;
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
        const MotionTrack *track = &controller.tracks[i];
        if (track->source == AXIS_SOURCE + axis && track->type == MAP_FOLLOW)
            *cooldown = 3;
    }
    if (state->activity[axis] > 0) {
        if (!*cooldown)
            track_start_axis(AXIS_SOURCE + axis);
        *ticks = 5;
        /* Keep the left timer refresh separate from its countdown. */
        if (!axis)
            __asm__("" : : "r"(&controller));
        return false;
    }
    return true;
}

static inline uint8_t press_direction(uint8_t previous, unsigned bit)
{
    uint8_t mask = 1u << bit;
    if (previous != mask)
        mapping_press(RIGHT_DIRECTIONS + bit);
    return mask;
}

static inline void direction_buttons(unsigned axis)
{
    const MappingState *state = &controller.mapping;
    /* The right stick owns sources 64..67, the left 68..71. */
    unsigned group = 1 - axis;
    uint8_t *last = &controller.axis_directions[group];
    if (__builtin_expect(state->activity[axis] < 81, false)) {
        *(volatile uint8_t *)last = 0;
        return;
    }
    uint8_t direction = axis_direction(state->filtered_x[axis], state->filtered_y[axis]);
    uint8_t mask;
    switch (direction) {
        case AXIS_UP:
            mask = press_direction(*last, AXIS_DIRECTIONS * group + AXIS_UP);
            break;
        case AXIS_RIGHT:
            mask = press_direction(*last, AXIS_DIRECTIONS * group + AXIS_RIGHT);
            break;
        case AXIS_DOWN:
            mask = press_direction(*last, AXIS_DIRECTIONS * group + AXIS_DOWN);
            break;
        case AXIS_LEFT:
            mask = press_direction(*last, AXIS_DIRECTIONS * group + AXIS_LEFT);
            break;
        default:
            mask = 0;
    }
    *last = mask;
}

static inline bool ease_right(uint8_t moving)
{
    /* A held stick and a running track independently inhibit the start.
     * Keep the previous activity byte until after scanning all tracks. */
    uint8_t active = 0;
    MappingState *state = &controller.mapping;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        unsigned type = controller.tracks[i].type;
        if (type >= MAP_RIGHT_AXIS && type <= MAP_PAN)
            active = 1;
    }
    if (!(moving | active) && state->activity[1] > 0)
        track_start_axis(AXIS_SOURCE + 1);
    if (state->activity[1] > 0) {
        state->active_ticks[1] = 1;
        return false;
    }
    return true;
}

void mapping_controls(void)
{
    const FlashplayInput *input = &controller.flashplay_input;
    MappingState *state = &controller.mapping;
    uint32_t buttons = input->buttons;
    controller.touch_alternate++;
    state->use_bank = 0;
    buttons_update(buttons);

    /* Both sticks belong to the same sample. Capture all four coordinates
     * before either normalization overwrites the raw axis values. */
    register uint8_t moving __asm__("r6") = state->activity[1];
    state->x[0] = input->axes[0] - 128;
    state->y[0] = input->axes[1] - 128;
    state->x[1] = input->axes[2] - 128;
    state->y[1] = input->axes[3] - 128;
    axis_normalize(0);
    axis_normalize(1);
    __asm__("" : : "r"(moving));

    state->x[2] = 0;
    state->y[2] = 0;
    state->magnitude[2] = 0;
    state->filtered_x[2] = 0;
    state->filtered_y[2] = 0;
    state->activity[2] = 0;
    /* The left stick can follow or emit direction buttons. Only the
     * right stick uses the previous sample to start an easing track. */
    switch (__builtin_expect(startup.mapping.axes[0].type, MAP_DIRECTION)) {
        case MAP_DIRECTION:
            direction_buttons(0);
            break;
        case MAP_FOLLOW:
            if (follow_axis(0) && state->active_ticks[0])
                state->active_ticks[0]--;
            break;
    }
    /* The right stick has a single countdown for follow and ease. */
    bool decay = false;
    switch (startup.mapping.axes[1].type) {
        case MAP_DIRECTION:
            direction_buttons(1);
            break;
        case MAP_EASE:
            decay = ease_right(moving);
            break;
        case MAP_FOLLOW:
            decay = follow_axis(1);
            break;
    }
    if (decay && state->active_ticks[1]) {
        state->active_ticks[1]--;
        /* Keep this store distinct from the follow timer refresh. */
        __asm__("" : : "r"(&controller));
    }
}
