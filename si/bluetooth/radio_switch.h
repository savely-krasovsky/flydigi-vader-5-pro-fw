#ifndef SI_RADIO_SWITCH_H
#define SI_RADIO_SWITCH_H

#include "bluetooth/radio_link.h"

void radio_set_lt_address(RadioFrame *frame, uint8_t address);
void radio_role_timeout(void);
void radio_role_received(RadioFrame *frame, RadioLink *link);
void radio_role_scan_prepare(RadioLink *link);
void radio_role_scan(RadioLink *link, uint16_t offset);
void radio_role_page(RadioLink *link, uint16_t offset);

#endif
