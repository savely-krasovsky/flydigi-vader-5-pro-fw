#include "bluetooth/worker.h"
#include "driver/br23.h"
#include "system/fault.h"

uint32_t worker_name_id(const char *name)
{
    unsigned length = 0;
    CRC->result = 0;
    do {
        CRC->input = name[length++];
    } while (name[length]);
    __builtin_pi32v2_csync();
    uint32_t forward = CRC->result;
    /* The second pass includes the terminator and omits the first byte. */
    CRC->result = 0;
    do {
        CRC->input = name[length];
    } while (--length);
    __builtin_pi32v2_csync();
    return forward | CRC->result << 16;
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
    list_add_tail(&worker->entry, head);
    return 0;
}

int worker_remove(Worker *worker)
{
    ListHead *entry = &worker->entry;
    WorkerGroup *group = worker->group;
    entry->previous->next = entry->next;
    entry->next->previous = entry->previous;
    entry->next = entry->previous = entry;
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

void workers_run(WorkerGroup *group)
{
    ListHead *head = &group->workers;
    ListHead *entry = head->next;
    while (entry != head) {
        Worker *worker = (Worker *)entry;
        entry = entry->next;
        if (worker->ready)
            worker->run(worker);
    }

    /* In the original an empty list passes the low address byte to wait.
     * With workers present, the smallest delay always replaces it. */
    unsigned delay = (uintptr_t)head;
    for (entry = head->next; entry != head; entry = entry->next) {
        Worker *worker = (Worker *)entry;
        if (worker->ready) {
            if (worker->delay) {
                cpu_assert_debug();
                for (;;) {
                }
            }
            return;
        }
        if (worker->delay < delay)
            delay = worker->delay;
    }
    group->wait(0, delay);
}

void workers_dispatch(WorkerGroup *group)
{
    workers_run(group);
}
