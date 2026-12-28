#ifndef SI_START_H
#define SI_START_H

#include <stdint.h>

void track_start_button(uint8_t binding, uint8_t delay);
uint8_t track_start_motion(uint8_t binding, uint8_t delay);
void track_start_axis(uint8_t source);

#endif
