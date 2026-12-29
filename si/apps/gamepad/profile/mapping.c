#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/index.h"
#include <string.h>

void mapping_clear(Mapper *mapper, Mapping *mapping)
{
    memset(mapping, UNBOUND, sizeof *mapping);
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        mapper->state.priority[i] = NO_MOTION_BINDING;
    mapper->state.has_replacement = 0;
}

void mapping_validate(Mapper *mapper, Mapping *mapping)
{
    if (mapping->signature != MAPPING_SIGNATURE ||
        (mapping->version != MAPPING_LEGACY && mapping->version != MAPPING_CURRENT))
        mapping_clear(mapper, mapping);
}

void mapping_reset(Mapper *mapper, Mapping *mapping,
                   int (*random_bytes)(uint8_t *output, uint8_t length))
{
    mapper->random_bytes = random_bytes;
    mapping_validate(mapper, mapping);
    memset(&mapper->state, 0, sizeof mapper->state);
    memset(mapper->tracks, 0, sizeof mapper->tracks);
    mapper->state.motion_enabled = 1;
    mapping_index(mapper, mapping);
}

uint8_t mapping_bank(Mapper *mapper, uint8_t source)
{
    if (source >= BANK_WORDS * BANK_BITS)
        return false;
    return ((1u << source % BANK_BITS) & mapper->state.bank[source / BANK_BITS]) != 0;
}

uint8_t mapping_active(Mapper *mapper, int8_t source)
{
    /* The bank uses unsigned indices. Ordinary controls pass signed
     * source IDs and reserve negative values for unbound controls. */
    uint8_t id = (uint8_t)source;
    if (mapper->state.use_bank == 1)
        return mapping_bank(mapper, id);
    if (id < BUTTON_SOURCES)
        return (mapper->state.buttons & (1u << id)) != 0;
    if (id < BUTTON_SOURCES + CHORD_SOURCES)
        return mapper->chords[id - BUTTON_SOURCES].active == 1;
    if (id >= RIGHT_DIRECTIONS && id < LEFT_DIRECTIONS + AXIS_DIRECTIONS) {
        /* The byte of each stick keeps the bit its directions have in this list. */
        unsigned direction = id - RIGHT_DIRECTIONS;
        return (mapper->axis_directions[direction / AXIS_DIRECTIONS] & (1u << direction)) != 0;
    }
    return false;
}
