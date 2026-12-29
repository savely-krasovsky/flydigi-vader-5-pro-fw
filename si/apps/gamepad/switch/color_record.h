#ifndef SI_SWITCH_COLOR_RECORD_H
#define SI_SWITCH_COLOR_RECORD_H

#include "apps/gamepad/include/records.h"
#include "apps/gamepad/switch/calibration.h"

enum { COLOR_SIGNATURE = 0x35 };

typedef struct {
    uint8_t signature;
    SwitchColors colors;
    uint8_t reserved[2];
} ColorRecord;

_Static_assert(sizeof(ColorRecord) == 16 && offsetof(ColorRecord, colors) == 1, "stored colors");

static inline void switch_save_colors(const SwitchColors *colors)
{
    /* As with the settings record, the two reserved bytes come from the stack. */
    ColorRecord record;
    const uint8_t *source = (const uint8_t *)colors;
    uint8_t *dest = (uint8_t *)&record;
    *dest++ = COLOR_SIGNATURE;
    for (unsigned i = 0; i < sizeof record.colors; ++i)
        dest[i] = source[i];
    records_write(RECORD_SWITCH_COLORS, &record, sizeof record);
}

#endif
