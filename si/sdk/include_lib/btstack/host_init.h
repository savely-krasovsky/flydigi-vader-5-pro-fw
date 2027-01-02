#ifndef SI_HOST_INIT_H
#define SI_HOST_INIT_H

#include "btstack/host_event.h"

/* HciHost.state */
enum { HOST_INITIALIZING = 1, HOST_ACTIVE = 2 };
/* HciHost.command once the startup sequence is over. */
enum { HOST_FINISHED = 36 };

/* The application chooses the link to start once HCI setup is complete.
 * It can activate the host before publishing an incoming request. */
void host_configured(void);
void host_activate(void);
void host_initialize(void);
void host_advertise(void);
/* After any disconnect the application decides whether to advertise again. */
void host_resume_advertising(const HciDisconnection *event);

#endif
