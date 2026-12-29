#ifndef SI_LMP_SCAN_H
#define SI_LMP_SCAN_H

#include "sdk/btctrler/discovery.h"
#include <stdbool.h>
#include <stdint.h>

void lmp_cancel_inquiry_scan(void);
void lmp_cancel_page_scan(void);
void lmp_scan_enable(uint8_t mode);
void begin_page(void *argument);
void lmp_page_complete(const uint8_t *address, int reason);
uint8_t lmp_name_pending(void);

extern PageRequest page_request;

extern const char page_complete_fields[];

#endif
