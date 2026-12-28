#ifndef SI_PROFILE_MAPPER_H
#define SI_PROFILE_MAPPER_H

#include "profile/mapping.h"
#include <stdint.h>

typedef struct {
    MappingState state;
    MotionTrack tracks[TRACK_COUNT];
    Chord chords[CHORD_SOURCES];
    uint8_t hold_ticks[BUTTON_SOURCES];
    uint8_t axis_directions[2];
    uint8_t previous_active[TRACK_COUNT];
    uint8_t touch_alternate;
    int (*random_bytes)(uint8_t *, uint8_t);
} Mapper;

/* The mapping in use, as Main uploads it. */
extern Mapping mapping;
extern Mapper mapper;

#endif
