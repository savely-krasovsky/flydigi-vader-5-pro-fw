#include "profile/mapping.h"
#include "reconstruction/ram.h"
#include <string.h>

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
        controller.mapping.priority[i] = NO_MOTION_BINDING;
    controller.mapping.has_replacement = 0;
}

void mapping_validate(const Mapping *profile)
{
    if (profile->signature != MAPPING_SIGNATURE ||
        (profile->version != MAPPING_LEGACY && profile->version != MAPPING_CURRENT))
        mapping_clear();
}
