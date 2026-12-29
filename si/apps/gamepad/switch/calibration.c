#include "apps/gamepad/switch/calibration.h"
#include "apps/gamepad/include/records.h"
#include "apps/gamepad/switch/color_record.h"
#include "apps/gamepad/switch/session.h"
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

/* The console uses a part of the user page only behind this tag. */
#define USER_TAG {0xb2, 0xa1}

enum { ERASED_BYTE = 0xff };
#define ERASED(size) {[0 ...(size) - 1] = ERASED_BYTE}
#define WHITE        {255, 255, 255}

/* The first horizontal offset, and its two bytes in the record. */
enum { HORIZONTAL_X = -688, HORIZONTAL_LOW = 0x50, HORIZONTAL_HIGH = 0xfd };

static const SwitchFactory factory_defaults = {.header = ERASED(27),
                                               .use_colors = 1,
                                               .reserved = ERASED(4),
                                               .sensors = SENSORS,
                                               .before_sticks = ERASED(5),
                                               .left = LEFT_STICK,
                                               .right = RIGHT_STICK,
                                               .before_colors = ERASED_BYTE,
                                               .colors = {{50, 50, 50}, WHITE, WHITE, WHITE, 0xff},
                                               .before_parameters = ERASED(35),
                                               .horizontal = {HORIZONTAL_X, 0, 4038},
                                               .parameters = {PARAMETERS, PARAMETERS},
                                               .tail = ERASED(22)};

static const UserCalibration user_defaults = {.left_tag = USER_TAG,
                                              .left = LEFT_STICK,
                                              .right_tag = USER_TAG,
                                              .right = RIGHT_STICK,
                                              .sensor_tag = USER_TAG,
                                              .sensors = SENSORS};

void switch_load_colors(SwitchSession *session)
{
    /* A short read leaves bytes from the previous stack user in the palette. */
    uint8_t record[sizeof(ColorRecord)];
    records_read(RECORD_SWITCH_COLORS, record, sizeof record);
    uint8_t *colors = (uint8_t *)&session->colors;
    if (record[offsetof(ColorRecord, signature)] == COLOR_SIGNATURE) {
        const uint8_t *saved = record + offsetof(ColorRecord, colors);
        for (unsigned i = 0; i < sizeof session->colors; ++i)
            colors[i] = saved[i];
    } else {
        const uint8_t *defaults = (const uint8_t *)&factory_defaults.colors;
        for (unsigned i = 0; i < sizeof session->colors; ++i)
            colors[i] = defaults[i];
    }
}

void switch_read_calibration(SwitchSession *session)
{
    switch_load_colors(session);
    SwitchFactory *factory = &session->factory;
    records_read(RECORD_SWITCH_FACTORY, factory, sizeof *factory);
    /* SI accepts either matching byte of the horizontal X offset. */
    const uint8_t *horizontal = (const uint8_t *)factory->horizontal;
    if (horizontal[0] != HORIZONTAL_LOW && horizontal[1] != HORIZONTAL_HIGH)
        memcpy(factory, &factory_defaults, sizeof *factory);

    uint8_t *colors = (uint8_t *)&factory->colors;
    for (unsigned i = 0; i < sizeof factory->colors; ++i)
        colors[i] = ((const uint8_t *)&session->colors)[i];

    uint8_t *user = (uint8_t *)&session->user;
    for (unsigned i = 0; i < sizeof session->user; ++i)
        user[i] = ERASED_BYTE;

    uint8_t *calibration = (uint8_t *)&session->user.calibration;
    const uint8_t *defaults = (const uint8_t *)&user_defaults;
    const size_t sticks = offsetof(UserCalibration, sensors);
    for (unsigned i = 0; i < sticks; ++i)
        calibration[i] = defaults[i];
    for (unsigned i = 0; i < sizeof(SensorCalibration); ++i)
        calibration[sticks + i] = defaults[sticks + i];
}
