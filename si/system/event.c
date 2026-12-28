#include "system/event.h"
#include "kernel/heap.h"
#include "base/list.h"
#include "kernel/interrupt.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "kernel/timer.h"
#include "kernel/trace.h"
#include "system/event_dispatch.h"
#include "system/event_hooks.h"
#include "system/event_queue.h"
#include "system/event_registry.h"

enum { KEY_LONG = 1, KEY_UP = 3, NO_KEY = 255 };

EventDispatcher events = {.filter_keys = 1, .timeout_ms = 40000};

void event_post(const SystemEvent *event)
{
    if (!events.queue && event_queue_create())
        return;
    if (event->type == EVENT_KEY) {
        interrupt_lock();
        if (events.filter_keys | events.key_busy) {
            if (event->key.action == KEY_LONG) {
                events.suppressed_key = event->key.value;
                interrupt_unlock();
                return;
            }
            if (event->key.action != KEY_UP && events.suppressed_key == event->key.value) {
                interrupt_unlock();
                return;
            }
            events.suppressed_key = NO_KEY;
        }
        interrupt_unlock();
    }
    /* A full ring still wakes the consumer. */
    if (event_enqueue(events.queue, event) != sizeof *event)
        trace_caller();
    if (events.ready)
        semaphore_post(events.ready);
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
    for (const EventHook *hook = event_hooks; hook < event_hooks_end; ++hook) {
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
    Listener *next = (Listener *)head->next;
    for (;;) {
        uint8_t type = current_event.type;
        bool any_task = !(events.selected_types & type) || events.broadcast;
        Listener *listener;
        for (;;) {
            listener = next;
            if ((ListHead *)listener == head) {
                free(completion);
                events.broadcast = 0;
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
        if (events.broadcast)
            current_event.consumed = 0;
        else if (current_event.consumed) {
            free(completion);
            return;
        }
        interrupt_lock();
        if (!owner && events.owner)
            owner = events.owner;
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
