#include "system/event_registry.h"
#include "base/list.h"
#include "base/system_config.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "system/malloc.h"
#include "kernel/task_config.h"
#include "system/task.h"
#include "system/event.h"
#include "system/event_dispatch.h"
#include "system/init.h"

enum { NO_MEMORY = -12 };

void append_listener(Listener *listener)
{
    list_insert_tail(&listener->link, &events.handlers);
}

int event_queue_create(void)
{
    events.queue = malloc(sizeof *events.queue + EVENT_POOL_SIZE_CONFIG);
    if (!events.queue)
        return NO_MEMORY;
    cbuf_init(events.queue, events.queue + 1, EVENT_POOL_SIZE_CONFIG);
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
    Listener *pool = malloc(EVENT_HANDLER_NUM_CONFIG * sizeof *pool);
    if (!pool)
        return NO_MEMORY;
    for (unsigned i = 0; i < EVENT_HANDLER_NUM_CONFIG; ++i) {
        pool[i].available = 1;
        pool[i].callback = NULL;
        append_listener(&pool[i]);
    }
    if (!events.queue)
        event_queue_create();
    task_create(event_task, NULL, event_name);
    return 0;
}

early_initcall(event_start);

void event_abort(void)
{
    p33_soft_reset();
}
