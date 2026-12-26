#ifndef SI_SWITCH_COLOR_RECORD_H
#define SI_SWITCH_COLOR_RECORD_H

#include "storage/router.h"
#include "switch/calibration.h"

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
    record.signature = COLOR_SIGNATURE;
    const uint8_t *source = (const uint8_t *)colors;
    uint8_t *dest = (uint8_t *)&record.colors;
    for (unsigned i = 0; i < sizeof record.colors; ++i)
        dest[i] = source[i];
    records_write(RECORD_SWITCH_COLORS, &record, sizeof record);
}

#endif
