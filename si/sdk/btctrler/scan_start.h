#ifndef SI_SCAN_START_H
#define SI_SCAN_START_H

#include "sdk/btctrler/activity.h"
#include <stdint.h>

/* The general inquiry access code: LAP 0x9e8b33 and its parity. */
extern const uint8_t general_inquiry_address[6];
extern const uint8_t general_inquiry_parity[5];

unsigned listen_for_page(RadioActivity *activity);
void radio_start_page_scan(void);
void radio_start_inquiry_scan(unsigned mode);

#endif
