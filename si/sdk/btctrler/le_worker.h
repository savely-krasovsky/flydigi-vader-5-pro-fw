#ifndef SI_LE_WORKER_H
#define SI_LE_WORKER_H

#include "sdk/btctrler/worker.h"

void le_process(Worker *worker);
void le_wake(void);

extern const char le_worker_name[11];

#endif
