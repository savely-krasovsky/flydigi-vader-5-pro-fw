#ifndef SI_RECONNECT_H
#define SI_RECONNECT_H

#include <stdint.h>

uint16_t reconnect_window(uint8_t requested);
void reconnect_if_requested(uint8_t requested);

#endif
