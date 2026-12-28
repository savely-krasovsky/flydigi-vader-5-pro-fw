#ifndef SI_HOST_INIT_H
#define SI_HOST_INIT_H

#include "bluetooth/host_event.h"

/* Messages of the host task, beside those of transport.h. */
enum { HOST_START = 0x400004, HOST_STOP = 0x400005 };
/* HciHost.state */
enum { HOST_INITIALIZING = 1, HOST_ACTIVE = 2 };
/* HciHost.command once the startup sequence is over. */
enum { HOST_FINISHED = 36 };

void host_start(void);
void host_restart(void);
void host_initialize(void);
void host_resume_advertising(const HciDisconnection *event);

extern const uint8_t fallback_name[13];
extern const uint8_t host_advertisement[22];

#endif
