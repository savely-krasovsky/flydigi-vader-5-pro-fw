#ifndef SI_RADIO_LINK_H
#define SI_RADIO_LINK_H

#include "bluetooth/baseband.h"

typedef struct RadioRoleSwitch {
    uint16_t slot_offset;
    uint8_t timeout;
    struct Page *page;
    struct PageScan *scan;
} RadioRoleSwitch;

_Static_assert(sizeof(RadioRoleSwitch) == 12 && offsetof(RadioRoleSwitch, page) == 4,
               "Radio role switch");

void radio_receive_limit(unsigned index, uint8_t percent);
extern const ActivityOps connection_ops;
void radio_sync_rx(RadioLink *link);
void radio_refresh_supervision(RadioLink *link);
void radio_link_release(RadioLink *link);

#endif
