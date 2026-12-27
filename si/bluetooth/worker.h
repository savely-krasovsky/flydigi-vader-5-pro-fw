#ifndef SI_BLUETOOTH_WORKER_H
#define SI_BLUETOOTH_WORKER_H

#include <stddef.h>
#include <stdint.h>
#include "base/list.h"

typedef struct Worker Worker;
typedef struct WorkerGroup WorkerGroup;
typedef void (*WorkerHandler)(Worker *worker);
typedef void (*WorkerDispatch)(WorkerGroup *group);

struct Worker {
    ListHead entry;
    WorkerGroup *group;
    const char *name;
    WorkerHandler run;
    uint8_t id, ready, delay;
};

struct WorkerGroup {
    ListHead workers;
    int (*start)(WorkerDispatch run, unsigned id);
    int (*stop)(unsigned id);
    int (*wait)(unsigned id, uint8_t delay);
    int (*wake)(void);
};

_Static_assert(sizeof(Worker) == 24 && offsetof(Worker, group) == 8 &&
                   offsetof(Worker, run) == 16 && offsetof(Worker, ready) == 21,
               "Controller worker");
_Static_assert(sizeof(WorkerGroup) == 24 && offsetof(WorkerGroup, workers) == 0 &&
                   offsetof(WorkerGroup, start) == 8 && offsetof(WorkerGroup, stop) == 12 &&
                   offsetof(WorkerGroup, wait) == 16 && offsetof(WorkerGroup, wake) == 20,
               "Controller task callbacks");

uint32_t worker_name_id(const char *name);
int worker_register(Worker *worker, const char *name, WorkerHandler run, WorkerGroup *group);
int worker_remove(Worker *worker);
int worker_wake(Worker *worker);
void workers_run(WorkerGroup *group);
void workers_dispatch(WorkerGroup *group);

#endif
