#ifndef SI_RADIO_SWITCH_H
#define SI_RADIO_SWITCH_H

#include "sdk/btctrler/radio_link.h"

/* How long either side waits for the other at each step of a role switch. */
enum {
    ROLE_PAGE_SLOTS = 16,
    ROLE_SCAN_SLOTS = 32,
    ROLE_POLL_SLOTS = 12,
    ROLE_EXTRA_SLOTS = 8,
};

void radio_set_lt_address(RadioFrame *frame, uint8_t address);
void radio_role_scan_prepare(RadioLink *link);
void radio_role_scan(RadioLink *link, uint16_t offset);
void radio_role_page(RadioLink *link, uint16_t offset);

#endif
