#ifndef SI_TOUCH_H
#define SI_TOUCH_H

#include "profile/report.h"
#include <stdint.h>

uint8_t flashplay_contacts(TouchReport *report, unsigned filter);

void flashplay_send_touch(const uint8_t *report);

#endif
