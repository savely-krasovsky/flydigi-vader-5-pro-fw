#include "btctrler/worker.h"
#include "driver/br23.h"
#include "kernel/assert.h"

uint32_t worker_name_id(const char *name)
{
    unsigned length = 0;
    JL_CRC->REG = 0;
    do {
        JL_CRC->FIFO = name[length++];
    } while (name[length]);
    __builtin_pi32v2_csync();
    uint32_t forward = JL_CRC->REG;
    /* The second pass runs backwards. It includes the terminator and omits the
     * first byte. */
    JL_CRC->REG = 0;
    do {
        JL_CRC->FIFO = name[length];
    } while (--length);
    __builtin_pi32v2_csync();
    return forward | JL_CRC->REG << 16;
}

int worker_register(Worker *worker, const char *name, WorkerHandler run, WorkerGroup *group)
{
    uint32_t id = worker_name_id(name);
    ListHead *head = &group->workers;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        Worker *other = (Worker *)entry;
        if (id == worker_name_id(other->name))
            return 0;
    }

    worker->run = run;
    worker->ready = 1;
    worker->delay = 0;
    worker->name = name;
    worker->group = group;
    if (head->next == head) {
        int result = group->start(workers_run, 0);
        if (result)
            return result;
    }
    list_insert_tail(&worker->entry, head);
    return 0;
}

void workers_run(WorkerGroup *group)
{
    ListHead *head = &group->workers;
    Worker *current = (Worker *)head->next;
    while ((ListHead *)current != head) {
        Worker *next = (Worker *)current->entry.next;
        if (current->ready)
            current->run(current);
        current = next;
    }
    /* The cursor now points to the sentinel. On an empty list its low
     * byte reaches wait. Otherwise the smallest worker delay wins. */
    int delay = (intptr_t)current;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        Worker *worker = (Worker *)entry;
        if (worker->ready) {
            BR23_ASSERT(!worker->delay);
            return;
        }
        delay = delay < worker->delay ? delay : worker->delay;
    }
    group->wait(0, delay);
}

void workers_dispatch(WorkerGroup *group)
{
    workers_run(group);
}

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
