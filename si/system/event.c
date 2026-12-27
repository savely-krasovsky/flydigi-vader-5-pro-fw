#include "system/event.h"
#include "reconstruction/startup.h"
#include "system/event_dispatch.h"
#include "base/list.h"
#include "system/event_hooks.h"
#include "system/event_queue.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include "system/message.h"
#include "system/semaphore.h"
#include "system/task_config.h"
#include "system/tick.h"
#include "system/timer.h"
#include <string.h>

enum { KEY_LONG = 1, KEY_UP = 3, NO_KEY = 255 };

EventDispatcher events = {.filter_keys = 1, .timeout_ms = 40000};

void event_post(const SystemEvent *event)
{
    if (!startup.events.queue && event_queue_create())
        return;
    if (event->type == EVENT_KEY) {
        interrupt_lock();
        if (startup.events.filter_keys | startup.events.key_busy) {
            if (event->key.action == KEY_LONG) {
                startup.events.suppressed_key = event->key.value;
                interrupt_unlock();
                return;
            }
            if (event->key.action != KEY_UP && startup.events.suppressed_key == event->key.value) {
                interrupt_unlock();
                return;
            }
            startup.events.suppressed_key = NO_KEY;
        }
        interrupt_unlock();
    }
    /* A full ring still wakes the consumer. */
    if (event_enqueue(startup.events.queue, event) != sizeof *event)
        trace_caller();
    if (startup.events.ready)
        semaphore_post(startup.events.ready);
}

static void deliver(Listener *listener, Semaphore *completion)
{
    enum { NOTIFY_TWO_ARGUMENTS = 0x202 };
    semaphore_create(completion, 0);
    uint32_t args[] = {(uintptr_t)listener->callback, NOTIFY_TWO_ARGUMENTS,
                       (uintptr_t)&current_event, (uintptr_t)listener->context,
                       (uintptr_t)completion};
    while (!listener->available) {
        MessageResult result = task_post(listener->task, MESSAGE_CALLBACK | listener->id, 5, args);
        if (result == MESSAGE_FULL) {
            task_delay(2);
            continue;
        }
        if (result == MESSAGE_OK) {
            listener->posting = 0;
            if (semaphore_wait(completion, events.timeout_ms / TICK_MS) == WAIT_TIMEOUT)
                event_abort();
        }
        break;
    }
    listener->posting = 0;
}

static void dispatch_event(Semaphore *completion)
{
    current_event.consumed = 0;
    for (unsigned i = 0; i < EVENT_HOOKS; ++i) {
        const EventHook *hook = &event_hooks[i];
        if (current_event.type & hook->types) {
            hook->callback(&current_event);
            if (current_event.consumed) {
                free(completion);
                return;
            }
        }
    }
    const char *owner = events.owner;
    interrupt_lock();
    ListHead *head = &events.handlers;
    for (ListHead *link = head->next; link != head; link = link->next) {
        Listener *listener = (Listener *)link;
        if (listener->available || !listener->callback || !(listener->mask & current_event.type))
            continue;
        if (owner && !events.broadcast && (events.selected_types & current_event.type) &&
            strcmp(listener->task, owner))
            continue;
        listener->posting = 1;
        interrupt_unlock();
        deliver(listener, completion);
        if (events.broadcast)
            current_event.consumed = 0;
        else if (current_event.consumed) {
            free(completion);
            return;
        }
        interrupt_lock();
        if (!owner)
            owner = events.owner;
    }
    free(completion);
    events.broadcast = 0;
    interrupt_unlock();
}

void event_task(void)
{
    Semaphore *ready = malloc(sizeof *ready);
    if (!ready)
        event_abort();
    semaphore_create(ready, 0);
    events.ready = ready;
    for (;;) {
        interrupt_lock();
        if (!event_dequeue(events.queue)) {
            interrupt_unlock();
            semaphore_wait(events.ready, 0);
            continue;
        }
        if (current_event.type == EVENT_KEY)
            events.key_busy = 1;
        interrupt_unlock();
        Semaphore *completion = malloc(sizeof *completion);
        if (!completion)
            event_abort();
        dispatch_event(completion);
        interrupt_lock();
        if (current_event.type == EVENT_KEY)
            events.key_busy = 0;
        interrupt_unlock();
    }
}
