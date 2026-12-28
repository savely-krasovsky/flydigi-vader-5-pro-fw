#ifndef SI_DISCOVERY_PORT_H
#define SI_DISCOVERY_PORT_H

#include <stdint.h>

void discovery_alarm(unsigned delay);

uint8_t radio_search_channel(uint8_t frequency);

#endif
