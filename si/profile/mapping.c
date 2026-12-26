#include "profile/mapping.h"
#include "reconstruction/ram.h"
#include <stdbool.h>
#include <string.h>

Mapping mapping = {.signature = MAPPING_SIGNATURE,
                   .version = MAPPING_CURRENT,
                   .header = {0x56, 0x78},
                   .axes = {{10, 40, 190, 34, 62, 0, 0, 0, 0},
                            {UNBOUND, 142, 87, 30, 22, 0, 0, 0, 0},
                            {UNBOUND, 40, 238, 30, 22, 0, 0, 0, 0}},
                   .motion = {[0 ... MOTION_BINDINGS - 1] = {.source = UNBOUND, .type = UNBOUND}},
                   .buttons = {{4, MAP_DIRECT, 173, 87},
                               {5, MAP_DIRECT, 113, 228},
                               {3, MAP_DIRECT, 241, 228},
                               {1, MAP_DIRECT, 177, 143},
                               {2, MAP_DIRECT, 175, 115},
                               {0, MAP_DIRECT, 215, 234},
                               [6 ... BUTTON_BINDINGS - 1] = {.source = UNBOUND, .type = UNBOUND}},
                   .steps = {[0 ... STEP_COUNT - 1] = {.type = UNBOUND, .x = UNBOUND}}};

void mapping_clear(void)
{
    memset(&mapping, UNBOUND, sizeof mapping);
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        controller.mapping.priority[i] = UNBOUND;
    controller.mapping.has_replacement = 0;
}

void mapping_validate(const Mapping *profile)
{
    if (profile->signature != MAPPING_SIGNATURE ||
        (profile->version != MAPPING_LEGACY && profile->version != MAPPING_CURRENT))
        mapping_clear();
}

static bool chord_source(unsigned source)
{
    return source >= BUTTON_SOURCES && source < BUTTON_SOURCES + CHORD_SOURCES;
}

/* Firmware scans each class in table order. There is space to run only
 * six motions, so a full class can crowd out all the following ones. */
typedef enum { CHORD, PRIORITY, NORMAL, DEFERRED, TOGGLE, SKIP } Order;

static Order order(const MotionBinding *binding, bool legacy)
{
    uint8_t type = binding->type, source = binding->source;
    if (legacy)
        return type == MAP_MOTION_PRIORITY ? PRIORITY : type == MAP_MOTION ? NORMAL : SKIP;
    if (chord_source(source) && (type == MAP_MOTION || type == MAP_MOTION_PRIORITY))
        return CHORD;
    if (source >= BUTTON_SOURCES)
        return SKIP;
    if (type == MAP_MOTION_PRIORITY)
        return PRIORITY;
    if (type == MAP_MOTION)
        return source == 10 || source == 12 ? DEFERRED : NORMAL;
    return type == MAP_TOGGLE ? TOGGLE : SKIP;
}

static void index_motion(MappingState *state, bool legacy)
{
    memset(state->priority, UNBOUND, sizeof state->priority);
    unsigned count = 0;
    for (Order group = CHORD; group < SKIP; group++)
        for (unsigned i = 0; i < MOTION_BINDINGS; i++) {
            if (order(&mapping.motion[i], legacy) != group)
                continue;
            state->priority[count++] = i;
            if (count == TRACK_COUNT || group == TOGGLE)
                return;
        }
}

static void index_buttons(MappingState *state)
{
    for (unsigned i = 0; i < 3; i++)
        state->auxiliary[i].source = UNBOUND;
    memset(controller.chords, UNBOUND, sizeof controller.chords);
    memset(controller.hold_ticks, 0, sizeof controller.hold_ticks);

    unsigned count = 0;
    for (unsigned i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &mapping.buttons[i];
        switch (button->type) {
            case MAP_AUXILIARY:
                /* Only this comparison treats the source as a signed byte. */
                if ((int8_t)button->source < BUTTON_SOURCES && count < 3)
                    state->auxiliary[count++] = (AuxiliaryBinding){button->source, button->first};
                break;
            case MAP_CHORD:
                if (chord_source(button->source) && !((button->first | button->second) & 0x60))
                    controller.chords[button->source - BUTTON_SOURCES] =
                        (Chord){button->first, button->second, 0};
                break;
            case MAP_REPLACE:
                state->has_replacement = 1;
                break;
        }
    }
}

void mapping_index(void)
{
    MappingState *state = &controller.mapping;
    memset(controller.tracks, 0, sizeof controller.tracks);
    state->toggle = 0;
    state->motion_lock = 0;
    state->motion_pressed = 0;
    state->origin_x = 0;
    state->origin_y = 0;
    if (mapping.axis_mode >= 4)
        mapping.axis_mode = 0;

    bool legacy = mapping.version == MAPPING_LEGACY;
    index_motion(state, legacy);
    if (!legacy)
        index_buttons(state);
    state->modifier = UNBOUND;
    for (unsigned i = 0; i < BUTTON_BINDINGS; i++)
        if (mapping.buttons[i].type == MAP_MODIFIER) {
            state->modifier = mapping.buttons[i].source;
            break;
        }
}
