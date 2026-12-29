#ifndef SI_RADIO_IDLE_H
#define SI_RADIO_IDLE_H

#include <stdint.h>

void radio_idle_set_deadline(uint32_t clock);
void radio_idle_enable(void);
void radio_idle_disable(void);
void classic_request_sleep(uint32_t delay);
uint32_t classic_sleep_timeout(void *context);

#endif
