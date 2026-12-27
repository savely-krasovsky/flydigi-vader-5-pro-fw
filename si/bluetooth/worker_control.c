#include "bluetooth/worker.h"

int worker_remove(Worker *worker)
{
    ListHead *entry = &worker->entry;
    WorkerGroup *group = worker->group;
    list_unlink(entry);
    if (group->workers.next == &group->workers)
        return group->stop(worker->id);
    return 0;
}

int worker_wake(Worker *worker)
{
    worker->delay = 0;
    worker->ready = 1;
    return worker->group->wake();
}
