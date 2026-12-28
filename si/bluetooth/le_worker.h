#ifndef SI_LE_WORKER_H
#define SI_LE_WORKER_H

#include "bluetooth/worker.h"

void le_process(Worker *worker);
void le_start(void);
void le_wake(void);
void le_reset(void);

extern const char le_worker_name[11];

#endif
