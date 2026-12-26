#include "switch/calibration.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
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

typedef struct {
    uint8_t signature;
    SwitchColors colors;
    uint8_t reserved[2];
} ColorRecord;

_Static_assert(sizeof(ColorRecord) == 16 && offsetof(ColorRecord, colors) == 1, "stored colors");

void switch_save_colors(void)
{
    /* As with the settings record, the two reserved bytes come from the stack. */
    ColorRecord record;
    record.signature = 0x35;
    record.colors = controller.colors;
    records_write(RECORD_SWITCH_COLORS, &record, sizeof record);
}

void switch_load_colors(void)
{
    ColorRecord record;
    records_read(RECORD_SWITCH_COLORS, &record, sizeof record);
    controller.colors = record.signature == 0x35 ? record.colors : factory_defaults.colors;
}

void switch_load_calibration(void)
{
    switch_load_colors();
    SwitchFactory *factory = &controller.switch_factory;
    records_read(RECORD_SWITCH_FACTORY, factory, sizeof *factory);
    /* SI accepts either matching byte of the horizontal X offset. */
    uint16_t offset = factory->horizontal[0];
    if ((offset & 255) != 0x50 && (offset >> 8) != 0xfd)
        *factory = factory_defaults;
    factory->colors = controller.colors;
    memset(&controller.switch_user, 0xff, sizeof controller.switch_user);
    controller.switch_user.calibration = user_defaults;
}
