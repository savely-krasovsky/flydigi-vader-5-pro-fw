#ifndef SI_BLUETOOTH_CONTROLLER_H
#define SI_BLUETOOTH_CONTROLLER_H

#include "bluetooth/worker.h"

extern WorkerGroup controller_workers;
extern volatile uint8_t controller_pending;

#endif
