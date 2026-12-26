#ifndef SI_RADIO_SLEEP_H
#define SI_RADIO_SLEEP_H

#include "driver/power.h"
#include "driver/br23.h"
#include <stdbool.h>

enum { BT_SLOT_US = 625, BT_PHASE_BUSY = 1 << 11 };

static inline unsigned radio_phase_us(void)
{
    return (BT_PHASE & 0x7ff) / 12;
}

void radio_rearm_sleep(void);
ListHead *radio_power_register(void *context, const PowerOps *ops);
bool radio_all_sleeping(void);
uint32_t radio_elapsed(uint32_t usec);

#endif
