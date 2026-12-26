#ifndef SI_SHUTDOWN_H
#define SI_SHUTDOWN_H

#include <stdint.h>

void shutdown_signal(void);
uint8_t shutdown_prepare(void);
_Noreturn void shutdown_power_off(void);

#endif
