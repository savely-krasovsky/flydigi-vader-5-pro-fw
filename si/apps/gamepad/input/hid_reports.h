#ifndef SI_HID_REPORTS_H
#define SI_HID_REPORTS_H

#include <stdint.h>

void xbox_update(uint32_t buttons, uint8_t hat, uint8_t lt, uint8_t rt);
void switch_update(uint32_t buttons, uint8_t hat);

#endif
