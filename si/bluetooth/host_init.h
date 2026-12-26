#ifndef SI_HOST_INIT_H
#define SI_HOST_INIT_H

#include <stdint.h>

enum { HOST_START = 0x400004 };
enum { HOST_INITIALIZING = 1, HOST_ACTIVE = 2, HOST_FINISHED = 36 };

void host_start(void);
void host_restart(void);
void host_initialize(void);
void host_resume_advertising(const uint8_t *event);

#endif
