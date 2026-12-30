#ifndef SI_BR23_SETUP_H
#define SI_BR23_SETUP_H

#include <stdint.h>

void setup_arch(void);
void wdt_init(uint8_t timeout);
void reset_source_dump(void);
uint8_t power_reset_source_dump(void);

/* The Bluetooth controller owns the two crystal load settings. */
void bt_set_osc_cap(uint8_t cap_l, uint8_t cap_r);

#endif
