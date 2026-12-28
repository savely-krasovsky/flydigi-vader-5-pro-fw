/* The registry and its inline list operations use the same BR23
 * short calls for pool insertion, queue startup and registration. */
#pragma code_seg(".text.append_listener")
#include "system/event.h"
#include "system/init.h"
#include "system/event_dispatch.h"
#include "reconstruction/startup.h"
#include "base/list.h"
#include "driver/crc.h"
#include "driver/p33.h"
#include "system/event_queue.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include "system/tick.h"
#include <string.h>

enum { NO_KEY = 255, NO_MEMORY = -12 };

void append_listener(Listener *listener)
{
    list_insert_tail(&listener->link, &startup.events.handlers);
}

int event_queue_create(void)
{
    startup.events.queue = malloc(sizeof(EventQueue) + EVENT_BUFFER_SIZE);
    if (!startup.events.queue)
        return NO_MEMORY;
    event_queue_init(startup.events.queue, (uint8_t *)(startup.events.queue + 1));
    return 0;
}

int event_start(void)
{
    if (startup.events.initialized)
        return 0;
    startup.events.initialized = 1;
    startup.events.suppressed_key = NO_KEY;
    startup.events.owner = NULL;
    startup.events.sequence = 0;
    ListHead *head = &startup.events.handlers;
    head->previous = head->next = head;
    Listener *pool = malloc(2 * sizeof *pool);
    if (!pool)
        return NO_MEMORY;
    for (unsigned i = 0; i < 2; ++i) {
        pool[i].available = 1;
        pool[i].callback = NULL;
        append_listener(&pool[i]);
    }
    if (!startup.events.queue)
        event_queue_create();
    task_launch(event_task, event_name);
    return 0;
}

early_initcall(event_start);

void event_abort(void)
{
    p33_reset();
}

void event_register(uint8_t priority, EventHandler callback)
{
    if (!startup.events.initialized && event_start())
        return;
    /* The first two registrations take their storage from the pool. */
    ListHead *head = &startup.events.handlers;
    Listener *listener = (void *)head->next;
    while ((ListHead *)listener != head && !listener->available)
        listener = (void *)listener->link.next;
    if ((ListHead *)listener == head) {
        listener = malloc(sizeof *listener);
        if (!listener)
            return;
    } else {
        interrupt_lock();
        ListHead *previous = listener->link.previous;
        ListHead *next = listener->link.next;
        list_connect(next, previous);
        interrupt_unlock();
    }
    listener->context = NULL;
    listener->callback = callback;
    listener->mask = UINT8_MAX;
    listener->priority = priority;
    listener->task = task_current_name();
    if (!listener->task)
        event_abort();
    listener->available = listener->posting = 0;
    /* The registration CRC covers the whole record, including the
     * existing links and the low half of the system tick count. */
    listener->id = startup.runtime.jiffies;
    listener->id = crc16(listener, sizeof *listener);

    interrupt_lock();
    ListHead *pos = head->next;
    while (pos != head && ((Listener *)pos)->priority >= priority)
        pos = pos->next;
    if (pos == head)
        append_listener(listener);
    else {
        ListHead *previous = pos->previous;
        pos->previous = &listener->link;
        listener->link.next = pos;
        listener->link.previous = previous;
        previous->next = &listener->link;
    }
    interrupt_unlock();
}

#pragma code_seg(".text.event_post")

bool listener_matches_owner(const Listener *listener, const char *owner)
{
    return !owner || !strcmp(listener->task, owner);
}
