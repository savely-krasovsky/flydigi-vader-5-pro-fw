#ifndef SI_BUS_H
#define SI_BUS_H

#include "link/wire.h"
#include <stdbool.h>

typedef enum { BUS_IDLE, BUS_REQUEST, BUS_REPLY, BUS_POLL } BusPhase;

void bus_start(void);
/* Whether the bus has started and takes frames. */
bool bus_started(void);
/* The frame that the bus sends next. */
Frame *bus_staged(void);

#endif
