#include "profile/mapping.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"
#include <stdbool.h>
#include <string.h>

static void index_buttons(MappingState *state, const Mapping *profile)
{
    for (uint8_t i = 0; i < 3; i++)
        state->auxiliary[i].source = UNBOUND;
    uint8_t count = 0;
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        /* Only auxiliary bindings interpret the source as a signed byte. */
        if (button->type == MAP_AUXILIARY && (int8_t)button->source < BUTTON_SOURCES) {
            if (count >= 3)
                break;
            state->auxiliary[count].source = button->source;
            state->auxiliary[count].scale = button->first;
            count++;
        }
    }

    memset(controller.chords, UNBOUND, sizeof controller.chords);
    memset(controller.hold_ticks, 0, sizeof controller.hold_ticks);
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        if (button->type != MAP_CHORD)
            continue;
        uint8_t slot = button->source - BUTTON_SOURCES;
        if (slot >= CHORD_SOURCES)
            continue;
        if ((button->first & 0x7f) >= BUTTON_SOURCES || (button->second & 0x7f) >= BUTTON_SOURCES)
            continue;
        Chord *chord = &controller.chords[slot];
        chord->first = button->first;
        chord->second = button->second;
        chord->active = 0;
    }
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        if (profile->buttons[i].type == MAP_REPLACE) {
            state->has_replacement = 1;
            break;
        }
    }
}

/* The older format leaves the chord and auxiliary tables untouched. */
static void index_legacy(MappingState *state, const Mapping *profile)
{
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        state->priority[i] = NO_MOTION_BINDING;
    uint8_t count = 0;
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (count < TRACK_COUNT && binding->type == MAP_MOTION_PRIORITY) {
            state->priority[count++] = i;
        }
    }
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (count < TRACK_COUNT && binding->type == MAP_MOTION) {
            state->priority[count++] = i;
        }
    }

    state->modifier = UNBOUND;
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        if (button->type == MAP_MODIFIER) {
            state->modifier = button->source;
            break;
        }
    }
}

void mapping_index(void)
{
    MappingState *state = &controller.mapping;
    Mapping *profile = &startup.mapping;
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        memset(&controller.tracks[i], 0, sizeof controller.tracks[i]);
    state->toggle = 0;
    state->anchor = (MotionAnchor){.locked = 0, .pressed = 0, .x = 0, .y = 0};
    bool valid_mode = profile->axis_mode < 4;
    if (!valid_mode)
        profile->axis_mode = 0;

    if (profile->version == MAPPING_LEGACY) {
        index_legacy(state, profile);
        return;
    }
    /* Each pass preserves table order. Chords take precedence, followed by
     * priority motions, ordinary buttons and finally sources 10 and 12.
     * Only the first toggle can claim a remaining track. */
    uint8_t count = 0;
    for (uint8_t i = 0; i < TRACK_COUNT; i++)
        state->priority[i] = NO_MOTION_BINDING;
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if ((binding->type == MAP_MOTION || binding->type == MAP_MOTION_PRIORITY) &&
            count < TRACK_COUNT && (uint8_t)(binding->source - BUTTON_SOURCES) < CHORD_SOURCES) {
            state->priority[count++] = i;
        }
    }
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (binding->type == MAP_MOTION_PRIORITY && count < TRACK_COUNT &&
            binding->source < BUTTON_SOURCES) {
            state->priority[count++] = i;
        }
    }
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (binding->type == MAP_MOTION && binding->source != 10 && binding->source != 12 &&
            count < TRACK_COUNT && binding->source < BUTTON_SOURCES) {
            state->priority[count++] = i;
        }
    }
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (binding->type == MAP_MOTION && (binding->source == 10 || binding->source == 12) &&
            count < TRACK_COUNT) {
            state->priority[count++] = i;
        }
    }
    for (uint8_t i = 0; i < MOTION_BINDINGS; i++) {
        const MotionBinding *binding = &profile->motion[i];
        if (binding->type == MAP_TOGGLE && count < TRACK_COUNT &&
            binding->source < BUTTON_SOURCES) {
            state->priority[count] = i;
            break;
        }
    }

    index_buttons(state, profile);

    state->modifier = UNBOUND;
    for (uint8_t i = 0; i < BUTTON_BINDINGS; i++) {
        const ButtonBinding *button = &profile->buttons[i];
        if (button->type == MAP_MODIFIER) {
            state->modifier = button->source;
            break;
        }
    }
}
