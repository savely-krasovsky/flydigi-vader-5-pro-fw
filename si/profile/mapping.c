#include "profile/mapping.h"
#include "profile/axis.h"
#include "profile/index.h"
#include "profile/mapper.h"
#include <string.h>

Mapper mapper;

Mapping mapping = {.signature = MAPPING_SIGNATURE,
                   .version = MAPPING_CURRENT,
                   .header = {0x56, 0x78},
                   .axes = {{10, 40, 190, 34, 62, 0, 0, 0, 0},
                            {UNBOUND, 142, 87, 30, 22, 0, 0, 0, 0},
                            {UNBOUND, 40, 238, 30, 22, 0, 0, 0, 0}},
                   .motion = {[0 ... MOTION_BINDINGS - 1] = {.source = UNBOUND, .type = UNBOUND}},
                   .buttons = {{4, MAP_DIRECT, .first = 173, .second = 87},
                               {5, MAP_DIRECT, .first = 113, .second = 228},
                               {3, MAP_DIRECT, .first = 241, .second = 228},
                               {1, MAP_DIRECT, .first = 177, .second = 143},
                               {2, MAP_DIRECT, .first = 175, .second = 115},
                               {0, MAP_DIRECT, .first = 215, .second = 234},
                               [6 ... BUTTON_BINDINGS - 1] = {.source = UNBOUND, .type = UNBOUND}},
                   .steps = {[0 ... STEP_COUNT - 1] = {.type = UNBOUND, .x = UNBOUND}}};

void mapping_clear(void)
{
    memset(&mapping, UNBOUND, sizeof mapping);
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        mapper.state.priority[i] = NO_MOTION_BINDING;
    mapper.state.has_replacement = 0;
}

void mapping_validate(const Mapping *profile)
{
    if (profile->signature != MAPPING_SIGNATURE ||
        (profile->version != MAPPING_LEGACY && profile->version != MAPPING_CURRENT))
        mapping_clear();
}

void mapping_start(int (*random_bytes)(uint8_t *output, uint8_t length))
{
    mapper.random_bytes = random_bytes;
    mapping_validate(&mapping);
    memset(&mapper.state, 0, sizeof mapper.state);
    memset(mapper.tracks, 0, sizeof mapper.tracks);
    mapper.state.motion_enabled = 1;
    mapping_index();
}

uint8_t mapping_bank(uint8_t source)
{
    unsigned word;
    if (source < 32) {
        word = 0;
    } else if (source < 64) {
        word = 1;
        source -= 32;
    } else if (source < 96) {
        word = 2;
        source -= 64;
    } else if (source < 128) {
        word = 3;
        source -= 96;
    } else
        return false;
    return ((1u << source) & mapper.state.bank[word]) != 0;
}

uint8_t mapping_active(int8_t source)
{
    /* The bank uses unsigned indices. Ordinary controls pass signed
     * source IDs and reserve negative values for unbound controls. */
    uint8_t id = source;
    if (mapper.state.use_bank == 1)
        return mapping_bank(id);
    int8_t chord = source - BUTTON_SOURCES;
    if (id < BUTTON_SOURCES) {
        if (mapper.state.buttons & (1u << source))
            return true;
    } else if ((uint8_t)chord < CHORD_SOURCES) {
        if (mapper.chords[chord].active == 1)
            return true;
    } else {
        switch (source) {
            case RIGHT_DIRECTIONS + AXIS_UP:
                if (mapper.axis_directions[0] & (1u << AXIS_UP))
                    return true;
                break;
            case RIGHT_DIRECTIONS + AXIS_RIGHT:
                if (mapper.axis_directions[0] & (1u << AXIS_RIGHT))
                    return true;
                break;
            case RIGHT_DIRECTIONS + AXIS_DOWN:
                if (mapper.axis_directions[0] & (1u << AXIS_DOWN))
                    return true;
                break;
            case RIGHT_DIRECTIONS + AXIS_LEFT:
                if (mapper.axis_directions[0] & (1u << AXIS_LEFT))
                    return true;
                break;
            case LEFT_DIRECTIONS + AXIS_UP:
                if (mapper.axis_directions[1] & (1u << (AXIS_DIRECTIONS + AXIS_UP)))
                    return true;
                break;
            case LEFT_DIRECTIONS + AXIS_RIGHT:
                if (mapper.axis_directions[1] & (1u << (AXIS_DIRECTIONS + AXIS_RIGHT)))
                    return true;
                break;
            case LEFT_DIRECTIONS + AXIS_DOWN:
                if (mapper.axis_directions[1] & (1u << (AXIS_DIRECTIONS + AXIS_DOWN)))
                    return true;
                break;
            case LEFT_DIRECTIONS + AXIS_LEFT:
                if (mapper.axis_directions[1] & (1u << (AXIS_DIRECTIONS + AXIS_LEFT)))
                    return true;
                break;
        }
    }
    return false;
}
