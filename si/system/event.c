/* The BR23 system event section keeps the producer and listener
 * service together. The ring and registry have separate entry points. */
#pragma code_seg(".text.event_post")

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
    /* BR23 reserves six words in the dispatcher frame. Only the five
     * words through the completion semaphore go into the mailbox. */
    uint32_t args[6];
    args[0] = (uintptr_t)listener->callback;
    args[1] = NOTIFY_TWO_ARGUMENTS;
    args[2] = (uintptr_t)&current_event;
    args[3] = (uintptr_t)listener->context;
    args[4] = (uintptr_t)completion;
    while (!listener->available) {
        MessageResult result = task_post(listener->task, MESSAGE_CALLBACK | listener->id, 5, args);
        if (result == MESSAGE_FULL) {
            task_delay(2);
            continue;
        }
        if (result == MESSAGE_OK) {
            listener->posting = 0;
            if (semaphore_wait(completion, startup.events.timeout_ms / TICK_MS) == WAIT_TIMEOUT)
                event_abort();
        }
        break;
    }
    listener->posting = 0;
}

static void dispatch_event(Semaphore *completion)
{
    current_event.consumed = 0;
    for (const EventHook *hook = event_hooks; hook < event_hooks_end; ++hook) {
        if (current_event.type & hook->types) {
            hook->callback(&current_event);
            if (current_event.consumed) {
                free(completion);
                return;
            }
        }
    }
    const char *owner = startup.events.owner;
    interrupt_lock();
    ListHead *head = &startup.events.handlers;
    Listener *next = (Listener *)head->next;
    for (;;) {
        uint8_t type = current_event.type;
        bool any_task = !(startup.events.selected_types & type) || startup.events.broadcast;
        Listener *listener;
        for (;;) {
            listener = next;
            if ((ListHead *)listener == head) {
                free(completion);
                startup.events.broadcast = 0;
                interrupt_unlock();
                return;
            }
            next = (Listener *)listener->link.next;
            if (listener->available || !listener->callback || !(listener->mask & type))
                continue;
            if (any_task || listener_matches_owner(listener, owner))
                break;
        }
        listener->posting = 1;
        interrupt_unlock();
        deliver(listener, completion);
        if (startup.events.broadcast)
            current_event.consumed = 0;
        else if (current_event.consumed) {
            free(completion);
            return;
        }
        interrupt_lock();
        if (!owner && startup.events.owner)
            owner = startup.events.owner;
        /* The callback may have changed the list while it was unlocked. */
        if (listener->link.next != (ListHead *)next)
            next = (Listener *)listener->link.next;
    }
}

void event_task(void)
{
    Semaphore *ready = malloc(sizeof *ready);
    if (!ready)
        event_abort();
    semaphore_create(ready, 0);
    startup.events.ready = ready;
    for (;;) {
        interrupt_lock();
        if (!event_dequeue(startup.events.queue)) {
            interrupt_unlock();
            semaphore_wait(startup.events.ready, 0);
            continue;
        }
        if (current_event.type == EVENT_KEY)
            startup.events.key_busy = 1;
        interrupt_unlock();
        Semaphore *completion = malloc(sizeof *completion);
        if (!completion)
            event_abort();
        dispatch_event(completion);
        interrupt_lock();
        if (current_event.type == EVENT_KEY)
            startup.events.key_busy = 0;
        interrupt_unlock();
    }
}
