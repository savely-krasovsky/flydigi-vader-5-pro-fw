#ifndef SI_BR23_SETUP_H
#define SI_BR23_SETUP_H

#include <stdint.h>

void setup_arch(void);

/* The Bluetooth controller owns the two crystal load settings. */
void bt_set_osc_cap(uint8_t cap_l, uint8_t cap_r);

#endif
