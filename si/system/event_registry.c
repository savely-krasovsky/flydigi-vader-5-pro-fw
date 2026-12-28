#include "system/event.h"
#include "kernel/init.h"
#include "system/event_dispatch.h"
#include "reconstruction/initial.h"
#include "base/list.h"
#include "driver/crc.h"
#include "driver/p33.h"
#include "system/event_queue.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "kernel/task_config.h"
#include "kernel/tick.h"
#include <string.h>

enum { NO_KEY = 255, NO_MEMORY = -12 };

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
    Listener *pool = malloc(2 * sizeof *pool);
    if (!pool)
        return NO_MEMORY;
    for (unsigned i = 0; i < 2; ++i) {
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

void event_register(uint8_t priority, EventHandler callback)
{
    if (!events.initialized && event_start())
        return;
    /* The first two registrations take their storage from the pool. */
    ListHead *head = &events.handlers;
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
    listener->id = runtime.jiffies;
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

bool listener_matches_owner(const Listener *listener, const char *owner)
{
    return !owner || !strcmp(listener->task, owner);
}
