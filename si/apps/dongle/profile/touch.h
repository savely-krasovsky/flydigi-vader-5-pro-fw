#ifndef SI_TOUCH_H
#define SI_TOUCH_H

#include "profile/report.h"
#include <stdint.h>

/* How often a changed contact is reported. */
enum { TRANSMISSIONS = 3 };

/* The number of a contact. The two bits below it tell that it is down. */
static inline unsigned contact_id(unsigned index)
{
    return index << 2;
}

static inline void contact_copy(Contact *out, const Contact *source)
{
    out->id = source->id;
    out->x_low = source->x_low;
    out->x_high = source->x_high;
    out->y_low = source->y_low;
    out->y_high = source->y_high;
}

/* What flashplay_contacts reports: all contacts, or only that of the locked anchor. */
enum { ALL_CONTACTS, ANCHOR_CONTACT };

uint8_t flashplay_contacts(Mapper *mapper, const Mapping *mapping, TouchReport *report,
                           unsigned filter);

void flashplay_send_touch(FlashplayState *flashplay, const uint8_t *report);

#endif
