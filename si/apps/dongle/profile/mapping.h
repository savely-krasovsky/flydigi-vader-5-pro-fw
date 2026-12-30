#ifndef SI_MAPPING_H
#define SI_MAPPING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    MAPPING_SIGNATURE = 0xfd,
    MAPPING_LEGACY = 0xbb,
    MAPPING_CURRENT = 0xcc,
    UNBOUND = 0xff,
    NO_MOTION_BINDING = -1,
    BUTTON_SOURCES = 32,
    CHORD_SOURCES = 12,
    MOTION_BINDINGS = 15,
    BUTTON_BINDINGS = 60,
    STEP_COUNT = 60,
    TRACK_COUNT = 6
};

enum { STICK_LEFT, STICK_RIGHT, STICK_VIRTUAL, AXIS_BINDINGS };

/* How the coordinates are turned for the screen (Mapping.axis_mode). */
enum {
    ORIENTATION_CLOCKWISE,
    ORIENTATION_DIRECT,
    ORIENTATION_COUNTERCLOCKWISE,
    ORIENTATION_REVERSED,
    ORIENTATIONS
};

enum {
    MAP_DIRECT = 1,
    MAP_TAP = 2,
    MAP_DELAYED = 3,
    MAP_REPLACE = 4,
    MAP_CANCEL_MOTION = 5,
    MAP_MODIFIER = 6,
    MAP_RELEASE = 7,
    MAP_CHORD = 8,
    MAP_FOLLOW = 10,
    MAP_MOTION = 11,
    MAP_EASE = 13,
    MAP_DIRECTION = 14,
    MAP_TOGGLE = 15,
    MAP_LEFT_AXIS = 20,
    MAP_RIGHT_AXIS = 21,
    MAP_AXIS_SWITCH = 22,
    MAP_PAN = 23,
    MAP_THRESHOLD = 24,
    MAP_LOCK_AXIS = 27,
    MAP_REPEAT = 30,
    MAP_MOTION_HELD = 31,
    MAP_CENTER = 32,
    MAP_DRAG = 33,
    MAP_MOTION_PRIORITY = 34,
    MAP_HOLD = 35,
    MAP_CENTER_HELD = 36,
    MAP_SEQUENCE = 40,
    MAP_SEQUENCE_RELEASE = 41,
    MAP_SEQUENCE_HELD = 42,
    MAP_AUXILIARY = 50,
    MAP_PULSE = 51
};

typedef struct {
    uint8_t type, x, y, scale_x, scale_y, ramp, delay, options, threshold;
} AxisBinding;

typedef struct {
    uint8_t source, type, x, y, scale_x, scale_y, curve_x, curve_y;
} MotionBinding;

typedef struct {
    uint8_t source, type;
    union {
        struct {
            uint8_t first, second;
        };
        struct {
            int8_t step;
            uint8_t cancel;
        } sequence;
    };
} ButtonBinding;

enum {
    STEP_TOUCH = 1,
    STEP_DRAG,
    STEP_LEFT,
    STEP_RIGHT,
    STEP_LEFT_REVERSE,
    STEP_RIGHT_REVERSE,
    STEP_LEFT_EXCLUSIVE,
    STEP_LEFT_REVERSE_EXCLUSIVE
};

typedef struct {
    uint8_t type, x, y;
    int8_t dx, dy;
    uint8_t duration, delay, next;
} MotionStep;

typedef struct {
    uint8_t signature, version, header[13], axis_mode;
    AxisBinding axes[AXIS_BINDINGS];
    MotionBinding motion[MOTION_BINDINGS];
    ButtonBinding buttons[BUTTON_BINDINGS];
    MotionStep steps[STEP_COUNT];
    uint8_t tail[17];
} Mapping;

/* A key of a chord with this bit stays pressed for the game as well. */
enum { KEEP_BUTTON = 0x80 };

typedef struct {
    uint8_t first, second;
    volatile uint8_t active;
} Chord;

enum { AUXILIARY_BINDINGS = 3, BANK_BITS = 32, BANK_WORDS = 4 };

typedef struct {
    uint8_t source, scale;
} AuxiliaryBinding;

typedef struct {
    uint8_t id, x_low, x_high, y_low, y_high;
} Contact;

typedef struct {
    uint8_t locked, pressed;
    uint16_t x, y;
} MotionAnchor;

typedef struct {
    uint32_t buttons;
    int8_t x[AXIS_BINDINGS], y[AXIS_BINDINGS], magnitude[AXIS_BINDINGS];
    int8_t filtered_x[AXIS_BINDINGS], filtered_y[AXIS_BINDINGS], activity[AXIS_BINDINGS];
    uint8_t active_ticks[AXIS_BINDINGS];
    uint8_t cooldown[AXIS_BINDINGS], left_block, before_motion_timeout;
    uint8_t motion_cooldown, held_cooldown, motion_ticks, before_delta;
    int16_t motion_dx, motion_dy;
    uint8_t output;
    int8_t priority[TRACK_COUNT];
    uint8_t toggle, has_replacement, suppression;
    uint32_t bank[BANK_WORDS];
    uint8_t before_motion[2];
    int16_t gyro_x, gyro_y;
    MotionAnchor anchor;
    uint8_t modifier;
    Contact contacts[TRACK_COUNT];
    uint8_t repeats[TRACK_COUNT];
    uint8_t before_output[20];
    uint8_t direct_ticks, motion_enabled, use_bank;
    AuxiliaryBinding auxiliary[AUXILIARY_BINDINGS];
    uint8_t pulse_ticks, tail[5];
} MappingState;

typedef struct {
    uint8_t active, released, source, type;
    uint16_t x, y, target_x, target_y;
    uint8_t scale_x, scale_y;
    union {
        uint8_t duration;
        int8_t curve_x;
    };
    union {
        uint8_t step, threshold;
        int8_t curve_y;
    };
    union {
        int16_t dx, held_ticks;
    };
    int16_t dy;
    union {
        struct {
            uint16_t ticks;
            uint8_t delay;
            volatile uint8_t engaged;
        };
        /* Loading a step publishes activation and age as separate halfwords. */
        volatile struct {
            uint16_t ticks, activation;
        } timing;
    };
    uint8_t triggered;
    int8_t held_x, held_y, held_magnitude;
    uint8_t followed, direction;
    uint8_t next, cancel, remaining, start_delay, binding, reserved;
} MotionTrack;

_Static_assert(sizeof(AxisBinding) == 9 && sizeof(MotionBinding) == 8 && sizeof(ButtonBinding) == 4,
               "mapping records");
_Static_assert(offsetof(ButtonBinding, sequence.step) == 2 &&
                   offsetof(ButtonBinding, sequence.cancel) == 3,
               "sequence binding");
_Static_assert(sizeof(MotionStep) == 8 && offsetof(MotionStep, duration) == 5, "macro step");
_Static_assert(sizeof(Mapping) == 900 && offsetof(Mapping, axes) == 16 &&
                   offsetof(Mapping, motion) == 43 && offsetof(Mapping, buttons) == 163 &&
                   offsetof(Mapping, steps) == 403,
               "mapped profile");
_Static_assert(
    sizeof(MappingState) == 148 && offsetof(MappingState, x) == 4 &&
        offsetof(MappingState, filtered_x) == 13 && offsetof(MappingState, activity) == 19 &&
        offsetof(MappingState, cooldown) == 25 && offsetof(MappingState, motion_dx) == 34 &&
        offsetof(MappingState, output) == 38 && offsetof(MappingState, priority) == 39 &&
        offsetof(MappingState, toggle) == 45 && offsetof(MappingState, bank) == 48 &&
        offsetof(MappingState, gyro_x) == 66 && sizeof(MotionAnchor) == 6 &&
        offsetof(MotionAnchor, x) == 2 && offsetof(MotionAnchor, y) == 4 &&
        offsetof(MappingState, anchor) == 70 && offsetof(MappingState, modifier) == 76 &&
        offsetof(MappingState, contacts) == 77 && offsetof(MappingState, repeats) == 107 &&
        offsetof(MappingState, auxiliary) == 136 && offsetof(MappingState, pulse_ticks) == 142,
    "active profile");
_Static_assert(sizeof(MotionTrack) == 36 && offsetof(MotionTrack, dx) == 16 &&
                   offsetof(MotionTrack, ticks) == 20 &&
                   offsetof(MotionTrack, timing.ticks) == 20 &&
                   offsetof(MotionTrack, timing.activation) == 22 &&
                   offsetof(MotionTrack, delay) == 22 && offsetof(MotionTrack, engaged) == 23 &&
                   offsetof(MotionTrack, triggered) == 24 && offsetof(MotionTrack, next) == 30 &&
                   offsetof(MotionTrack, binding) == 34,
               "motion track");

/* What the mapper remembers between frames. */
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

void mapping_clear(Mapper *mapper, Mapping *mapping);
void mapping_validate(Mapper *mapper, Mapping *mapping);
/* The contact handlers compare this byte with the pressed code, 1. */
uint8_t mapping_bank(const Mapper *mapper, uint8_t source);
uint8_t mapping_active(const Mapper *mapper, int8_t source);

void mapping_reset(Mapper *mapper, Mapping *mapping,
                   int (*random_bytes)(uint8_t *output, uint8_t length));

/* Start the mapper anew with the mapping it has. */
void mapping_start(int (*random_bytes)(uint8_t *output, uint8_t length));

#endif
