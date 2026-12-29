#ifndef SI_WIRE_H
#define SI_WIRE_H

#include <stddef.h>
#include <stdint.h>

enum {
    SYNC_FIRST = 0x5a,
    SYNC_SECOND = 0xa5,
    FRAME_SIZE = 32,
    CHUNK_SIZE = 24,
    SERIAL_SIZE = 13,
    REJECTED_INDEX = 0xff
};

typedef enum {
    SELECT = 0x20,
    PAIR = 0x22,
    IDENTIFY = 0x23,
    EXCHANGE = 0x24,
    ANIMATION = 0x31,
    DISPLAY = 0x32,
    COLORS = 0x33
} Command;

typedef enum {
    GROUP_SWITCH = 1,
    GROUP_BLUETOOTH,
    GROUP_SERVICE,
    GROUP_FLASHPLAY,
    GROUP_WIRED
} Group;
typedef enum { ACTION_OFF, ACTION_CONNECT, ACTION_PAIR } Action;

typedef struct {
    uint8_t percent;
    union {
        uint8_t axes[4];
        struct {
            uint8_t lx, ly, rx, ry;
        };
    };
    uint8_t buttons[4], reserved;
    int16_t gyro[3], accel[3];
    union {
        uint8_t triggers[2];
        struct {
            uint8_t lt, rt;
        };
    };
} MainSample;

typedef struct {
    uint8_t pairing;
    uint8_t buttons[4];
    uint8_t power, link, status;
    uint8_t left, right;
} BoardReport;

enum {
    DISPLAY_OFF,
    DISPLAY_TRANSITION,
    DISPLAY_PROFILE,
    DISPLAY_IDLE,
    DISPLAY_DOCK,
    DISPLAY_CALIBRATION
};

typedef struct {
    uint8_t transport, link, enabled, battery, mode;
} DisplayState;

typedef struct {
    uint8_t index, count, size;
    uint8_t data[CHUNK_SIZE];
} Chunk;

/* Every member has byte alignment. MainSample is copied out of the frame
 * before any of its signed halfwords are read. */
typedef struct {
    uint8_t sync[2];
    uint8_t command; /* Command */
    uint8_t size;
    union {
        uint8_t payload[FRAME_SIZE - 5];
        struct {
            uint8_t group, action; /* Group, Action */
        } select;
        uint8_t pair; /* Action */
        struct {
            uint8_t version[2], model;
            uint8_t serial[SERIAL_SIZE];
        } identify;
        uint8_t sample[sizeof(MainSample)];
        DisplayState display;
        Chunk chunk;
        struct {
            uint8_t version[2], ready;
        } identity;
        BoardReport report;
        uint8_t result;
    };
    uint8_t checksum;
} Frame;

_Static_assert(sizeof(MainSample) == 24 && offsetof(MainSample, axes) == 1 &&
                   offsetof(MainSample, buttons) == 5,
               "Main output");
_Static_assert(offsetof(MainSample, gyro) == 10 && offsetof(MainSample, accel) == 16, "IMU");
_Static_assert(offsetof(MainSample, lt) == 22 && offsetof(MainSample, rt) == 23, "triggers");
_Static_assert(sizeof(BoardReport) == 10 && offsetof(BoardReport, buttons) == 1, "SI input");
_Static_assert(offsetof(BoardReport, power) == 5 && offsetof(BoardReport, left) == 8, "feedback");
_Static_assert(sizeof(DisplayState) == 5 && offsetof(DisplayState, mode) == 4, "display");
_Static_assert(sizeof(Chunk) == 27 && offsetof(Chunk, data) == 3, "upload");
_Static_assert(sizeof(Frame) == FRAME_SIZE && offsetof(Frame, command) == 2, "SPI frame");
_Static_assert(offsetof(Frame, payload) == 4 && offsetof(Frame, checksum) == 31, "SPI payload");
_Static_assert(offsetof(Frame, identify.serial) == 7, "controller serial");

#endif
