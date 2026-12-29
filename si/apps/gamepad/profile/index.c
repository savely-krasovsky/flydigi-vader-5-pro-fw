#include "apps/gamepad/profile/index.h"
#include "apps/gamepad/include/buttons.h"
#include "apps/gamepad/profile/mapping.h"
#include <stdbool.h>
#include <string.h>

/* Which motions get a track first. */
enum { RANK_CHORD, RANK_PRIORITY, RANK_BUTTON, RANK_LEFT_SHOULDER, RANK_NONE };

static void index_auxiliary(MappingState *state, const Mapping *profile)
{
    for (uint8_t i = 0; i < AUXILIARY_BINDINGS; i++)
        state->auxiliary[i].source = UNBOUND;
    uint8_t count = 0;
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        /* Only auxiliary bindings interpret the source as a signed byte. */
        if (button->type == MAP_AUXILIARY && (int8_t)button->source < BUTTON_SOURCES) {
            if (count >= AUXILIARY_BINDINGS)
                break;
            state->auxiliary[count].source = button->source;
            state->auxiliary[count].scale = button->first;
            count++;
        }
    }
}

static void index_chords(Mapper *mapper, const Mapping *profile)
{
    memset(mapper->chords, UNBOUND, sizeof mapper->chords);
    memset(mapper->hold_ticks, 0, sizeof mapper->hold_ticks);
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        if (button->type != MAP_CHORD)
            continue;
        uint8_t slot = button->source - BUTTON_SOURCES;
        if (slot >= CHORD_SOURCES)
            continue;
        if ((button->first & ~KEEP_BUTTON) >= BUTTON_SOURCES ||
            (button->second & ~KEEP_BUTTON) >= BUTTON_SOURCES)
            continue;
        Chord *chord = &mapper->chords[slot];
        chord->first = button->first;
        chord->second = button->second;
        chord->active = 0;
    }
}

/* Nothing reads the flag. The comparison with the factory image covers it. */
static void index_replacement(MappingState *state, const Mapping *profile)
{
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        if (profile->buttons[i].type == MAP_REPLACE) {
            state->has_replacement = 1;
            break;
        }
    }
}

static void index_modifier(MappingState *state, const Mapping *profile)
{
    state->modifier = UNBOUND;
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        if (button->type == MAP_MODIFIER) {
            state->modifier = button->source;
            break;
        }
    }
}

/* Take the bindings of one rank in the order of the table. */
static uint8_t add_motions(MappingState *state, const Mapping *profile, uint8_t count,
                           unsigned (*rank)(const MotionBinding *binding), unsigned wanted)
{
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++)
        if (count < TRACK_COUNT && rank(&profile->motion[i]) == wanted)
            state->priority[count++] = (int8_t)i;
    return count;
}

static unsigned legacy_rank(const MotionBinding *binding)
{
    if (binding->type == MAP_MOTION_PRIORITY)
        return RANK_PRIORITY;
    return binding->type == MAP_MOTION ? RANK_BUTTON : RANK_NONE;
}

static unsigned motion_rank(const MotionBinding *binding)
{
    if (binding->type != MAP_MOTION && binding->type != MAP_MOTION_PRIORITY)
        return RANK_NONE;
    if ((uint8_t)(binding->source - BUTTON_SOURCES) < CHORD_SOURCES)
        return RANK_CHORD;
    if (binding->source >= BUTTON_SOURCES)
        return RANK_NONE;
    if (binding->type == MAP_MOTION_PRIORITY)
        return RANK_PRIORITY;
    return binding->source == LB || binding->source == LT ? RANK_LEFT_SHOULDER : RANK_BUTTON;
}

/* The older format leaves the chord and auxiliary tables untouched. */
static void index_legacy(MappingState *state, const Mapping *profile)
{
    uint8_t count = add_motions(state, profile, 0, legacy_rank, RANK_PRIORITY);
    add_motions(state, profile, count, legacy_rank, RANK_BUTTON);
    index_modifier(state, profile);
}

static void index_motions(MappingState *state, const Mapping *profile)
{
    uint8_t count = 0;
    for (unsigned rank = RANK_CHORD; rank < RANK_NONE; rank++)
        count = add_motions(state, profile, count, motion_rank, rank);
    /* Only the first toggle can claim a remaining track. */
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (binding->type == MAP_TOGGLE && count < TRACK_COUNT &&
            binding->source < BUTTON_SOURCES) {
            state->priority[count] = (int8_t)i;
            break;
        }
    }
}

void mapping_index(Mapper *mapper, Mapping *mapping)
{
    MappingState *state = &mapper->state;
    Mapping *profile = mapping;
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        memset(&mapper->tracks[i], 0, sizeof mapper->tracks[i]);
    state->toggle = 0;
    state->anchor = (MotionAnchor){.locked = 0, .pressed = 0, .x = 0, .y = 0};
    if (profile->axis_mode >= ORIENTATIONS)
        profile->axis_mode = ORIENTATION_CLOCKWISE;

    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        state->priority[i] = NO_MOTION_BINDING;
    if (profile->version == MAPPING_LEGACY) {
        index_legacy(state, profile);
        return;
    }
    index_motions(state, profile);
    index_auxiliary(state, profile);
    index_chords(mapper, profile);
    index_replacement(state, profile);
    index_modifier(state, profile);
}
