#include "switch/calibration.h"
#include "switch/color_record.h"
#include "switch/session_state.h"
#include "system/settings.h"
#include <string.h>

#define PAIR(x, y)  {(x) & 255, ((x) >> 8) | (((y) & 15) << 4), (y) >> 4}
#define CENTER      PAIR(2048, 2048)
#define POSITIVE    PAIR(2047, 2047)
#define LEFT_STICK  {POSITIVE, CENTER, CENTER}
#define RIGHT_STICK {CENTER, CENTER, POSITIVE}
#define SENSORS     {.accel_scale = {16384, 16384, 16384}, .gyro_scale = {15232, 15232, 15232}}
#define PARAMETERS                                                                                 \
    {PAIR(15, 1555),   PAIR(150, 3891),  PAIR(1236, 1345),                                         \
     PAIR(1345, 1345), PAIR(2503, 2503), PAIR(1587, 1587)}

#define ERASED(size) {[0 ...(size) - 1] = 0xff}
#define WHITE        {255, 255, 255}

static const SwitchFactory factory_defaults = {.header = ERASED(27),
                                               .use_colors = 1,
                                               .reserved = ERASED(4),
                                               .sensors = SENSORS,
                                               .before_sticks = ERASED(5),
                                               .left = LEFT_STICK,
                                               .right = RIGHT_STICK,
                                               .before_colors = 0xff,
                                               .colors = {{50, 50, 50}, WHITE, WHITE, WHITE, 0xff},
                                               .before_parameters = ERASED(35),
                                               .horizontal = {-688, 0, 4038},
                                               .parameters = {PARAMETERS, PARAMETERS},
                                               .tail = ERASED(22)};

static const UserCalibration user_defaults = {.left_tag = {0xb2, 0xa1},
                                              .left = LEFT_STICK,
                                              .right_tag = {0xb2, 0xa1},
                                              .right = RIGHT_STICK,
                                              .sensor_tag = {0xb2, 0xa1},
                                              .sensors = SENSORS};

void switch_load_colors(void)
{
    /* A short read leaves bytes from the previous stack user in the palette. */
    uint8_t record[sizeof(ColorRecord)];
    records_read(RECORD_SWITCH_COLORS, record, sizeof record);
    uint8_t *colors = (uint8_t *)&switch_session.colors;
    if (record[offsetof(ColorRecord, signature)] == COLOR_SIGNATURE) {
        const uint8_t *saved = record + offsetof(ColorRecord, colors);
        for (unsigned i = 0; i < sizeof switch_session.colors; ++i)
            colors[i] = saved[i];
    } else {
        const uint8_t *defaults = (const uint8_t *)&factory_defaults.colors;
        for (unsigned i = 0; i < sizeof switch_session.colors; ++i)
            colors[i] = defaults[i];
    }
}

void switch_load_calibration(void)
{
    switch_load_colors();
    SwitchFactory *factory = &switch_session.factory;
    records_read(RECORD_SWITCH_FACTORY, factory, sizeof *factory);
    /* SI accepts either matching byte of the horizontal X offset. */
    const uint8_t *horizontal = (const uint8_t *)factory->horizontal;
    if (horizontal[0] != 0x50 && horizontal[1] != 0xfd)
        memcpy(factory, &factory_defaults, sizeof *factory);

    uint8_t *colors = (uint8_t *)&factory->colors;
    for (unsigned i = 0; i < sizeof factory->colors; ++i)
        colors[i] = ((const uint8_t *)&switch_session.colors)[i];

    uint8_t *user = (uint8_t *)&switch_session.user;
    for (unsigned i = 0; i < sizeof switch_session.user; ++i)
        user[i] = 0xff;

    uint8_t *calibration = (uint8_t *)&switch_session.user.calibration;
    const uint8_t *defaults = (const uint8_t *)&user_defaults;
    const size_t sticks = offsetof(UserCalibration, sensors);
    for (unsigned i = 0; i < sticks; ++i)
        calibration[i] = defaults[i];
    for (unsigned i = 0; i < sizeof(SensorCalibration); ++i)
        calibration[sticks + i] = defaults[sticks + i];
}
