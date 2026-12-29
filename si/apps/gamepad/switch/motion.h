#ifndef SI_SWITCH_MOTION_H
#define SI_SWITCH_MOTION_H

#include <stdint.h>

/* Put the last motion samples into a report with its HID header. */
void motion_pack(uint8_t *report);

#endif
