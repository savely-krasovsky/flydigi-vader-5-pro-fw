#ifndef SI_SWITCH_CALIBRATION_H
#define SI_SWITCH_CALIBRATION_H

#include "apps/gamepad/input/stick.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t r, g, b;
} SwitchColor;

typedef struct {
    SwitchColor shell, buttons, left_grip, right_grip;
    uint8_t extra;
} SwitchColors;

/* The sticks have different orders for the centre and the two excursions. */
typedef struct {
    StickPair positive, center, negative;
} LeftStick;

typedef struct {
    StickPair center, negative, positive;
} RightStick;

typedef struct {
    int16_t accel_origin[3], accel_scale[3], gyro_origin[3], gyro_scale[3];
} SensorCalibration;

/* The Switch SPI protocol exposes separate factory and user pages. */
typedef struct {
    uint8_t header[27], use_colors, reserved[4];
    SensorCalibration sensors;
    uint8_t before_sticks[5];
    LeftStick left;
    RightStick right;
    uint8_t before_colors;
    SwitchColors colors;
    uint8_t before_parameters[35];
    int16_t horizontal[3];
    StickPair parameters[2][6];
    uint8_t tail[22];
} SwitchFactory;

typedef struct {
    uint8_t left_tag[2];
    LeftStick left;
    uint8_t right_tag[2];
    RightStick right;
    uint8_t sensor_tag[2];
    SensorCalibration sensors;
} UserCalibration;

typedef struct {
    uint8_t reserved[16];
    UserCalibration calibration;
} SwitchUser;

_Static_assert(sizeof(SwitchColors) == 13, "Switch packed data");
_Static_assert(sizeof(SensorCalibration) == 24 && offsetof(SensorCalibration, gyro_scale) == 18,
               "sensor spans");
_Static_assert(sizeof(SwitchFactory) == 192 && offsetof(SwitchFactory, sensors) == 0x20 &&
                   offsetof(SwitchFactory, left) == 0x3d &&
                   offsetof(SwitchFactory, right) == 0x46 &&
                   offsetof(SwitchFactory, colors) == 0x50 &&
                   offsetof(SwitchFactory, horizontal) == 0x80 &&
                   offsetof(SwitchFactory, parameters) == 0x86,
               "Switch SPI 6000");
_Static_assert(sizeof(SwitchUser) == 64 && offsetof(SwitchUser, calibration.left) == 0x12 &&
                   offsetof(SwitchUser, calibration.right) == 0x1d &&
                   offsetof(SwitchUser, calibration.sensors) == 0x28,
               "Switch SPI 8000");

typedef struct SwitchSession SwitchSession;

/* Take the colors from their record, or those of the factory. */
void switch_load_colors(SwitchSession *session);
/* Fill both pages that the console reads as SPI flash. */
void switch_read_calibration(SwitchSession *session);

#endif
