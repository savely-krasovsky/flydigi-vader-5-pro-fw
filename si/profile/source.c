#include "profile/mapping.h"
#include "reconstruction/ram.h"

bool mapping_bank(uint8_t source)
{
    if (source >= 128)
        return false;
    return controller.mapping.bank[source / 32] & (1u << (source % 32));
}

bool mapping_active(int source)
{
    uint8_t id = source;
    if (controller.mapping.use_bank == 1)
        return mapping_bank(id);
    if (id < BUTTON_SOURCES)
        return controller.mapping.buttons & (1u << id);
    if (id < BUTTON_SOURCES + CHORD_SOURCES)
        return controller.chords[id - BUTTON_SOURCES].active == 1;
    if (source >= 64 && source < 72) {
        unsigned bit = source - 64;
        return controller.axis_directions[bit / 4] & (1u << bit);
    }
    return false;
}
