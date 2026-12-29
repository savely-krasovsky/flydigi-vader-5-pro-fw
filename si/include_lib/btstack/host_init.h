#ifndef SI_HOST_INIT_H
#define SI_HOST_INIT_H

#include "include_lib/btstack/host_event.h"

/* Messages of the host task. */
enum { HOST_EVENT = 0x400001, HOST_ACL = 0x400002, HOST_START = 0x400004, HOST_STOP = 0x400005 };
/* HciHost.state */
enum { HOST_INITIALIZING = 1, HOST_ACTIVE = 2 };
/* HciHost.command once the startup sequence is over. */
enum { HOST_FINISHED = 36 };

void host_start(void);
/* The application chooses the link to start once HCI setup is complete.
 * It can activate the host before publishing an incoming request. */
void host_configured(void);
void host_activate(void);
void host_initialize(void);
void host_advertise(void);
/* After any disconnect the application decides whether to advertise again. */
void host_resume_advertising(const HciDisconnection *event);

#endif
