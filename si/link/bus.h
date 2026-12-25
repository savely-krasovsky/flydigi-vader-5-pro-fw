#ifndef SI_BUS_H
#define SI_BUS_H

#include "base/wire.h"

extern Frame main_tx;

typedef enum { BUS_IDLE, BUS_REQUEST, BUS_REPLY, BUS_POLL } BusPhase;

void bus_start(void);

#endif
