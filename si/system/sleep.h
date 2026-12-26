#ifndef SI_SLEEP_H
#define SI_SLEEP_H

#include <stdint.h>

void sleep_register(void);
uint32_t sleep_timeout(void *context);

#endif
