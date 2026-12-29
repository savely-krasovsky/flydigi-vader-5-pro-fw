#include "system/event_registry.h"
#include "base/list.h"
#include "driver/p33.h"
#include "kernel/heap.h"
#include "kernel/init.h"
#include "kernel/task_config.h"
#include "system/event.h"
#include "system/event_dispatch.h"
#include "system/event_queue.h"

enum { NO_MEMORY = -12, POOL_LISTENERS = 2 };

void append_listener(Listener *listener)
{
    list_insert_tail(&listener->link, &events.handlers);
}

int event_queue_create(void)
{
    events.queue = malloc(sizeof(EventQueue) + EVENT_BUFFER_SIZE);
    if (!events.queue)
        return NO_MEMORY;
    event_queue_init(events.queue, (uint8_t *)(events.queue + 1));
    return 0;
}

int event_start(void)
{
    if (events.initialized)
        return 0;
    events.initialized = 1;
    events.suppressed_key = NO_KEY;
    events.owner = NULL;
    events.sequence = 0;
    ListHead *head = &events.handlers;
    head->previous = head->next = head;
    Listener *pool = malloc(POOL_LISTENERS * sizeof *pool);
    if (!pool)
        return NO_MEMORY;
    for (unsigned i = 0; i < POOL_LISTENERS; ++i) {
        pool[i].available = 1;
        pool[i].callback = NULL;
        append_listener(&pool[i]);
    }
    if (!events.queue)
        event_queue_create();
    task_launch(event_task, event_name);
    return 0;
}

early_initcall(event_start);

void event_abort(void)
{
    p33_reset();
}
