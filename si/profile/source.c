#include "profile/axis.h"
#include "profile/mapper.h"
#include "profile/mapping.h"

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
