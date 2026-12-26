#include "system/event.h"
#include "reconstruction/initial.h"
#include "base/list.h"
#include "driver/crc.h"
#include "driver/p33.h"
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

enum { KEY_LONG = 1, KEY_UP = 3, NO_KEY = 255, NO_MEMORY = -12 };

typedef struct {
    uint8_t initialized, selected_types, broadcast, filter_keys;
    uint8_t key_busy, suppressed_key;
    int timeout_ms;
    const char *owner;
    EventQueue *queue;
    Semaphore *ready;
    unsigned sequence;
    ListHead handlers;
} EventDispatcher;

_Static_assert(sizeof(EventDispatcher) == 36 && offsetof(EventDispatcher, queue) == 16 &&
                   offsetof(EventDispatcher, handlers) == 28,
               "event dispatcher");

EventDispatcher events = {.filter_keys = 1, .timeout_ms = 40000};

int event_queue_create(void)
{
    events.queue = malloc(sizeof(EventQueue) + EVENT_BUFFER_SIZE);
    if (!events.queue)
        return NO_MEMORY;
    event_queue_init(events.queue, (uint8_t *)(events.queue + 1));
    return 0;
}

void event_post(const SystemEvent *event)
{
    if (!events.queue && event_queue_create())
        return;
    if (event->type == EVENT_KEY) {
        interrupt_lock();
        if (events.filter_keys || events.key_busy) {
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

typedef struct {
    ListHead link;
    void *context;
    EventHandler callback;
    const char *task;
    volatile uint8_t available, posting;
    uint8_t priority, mask;
    uint16_t id;
} Listener;

_Static_assert(sizeof(Listener) == 28 && offsetof(Listener, callback) == 12 &&
                   offsetof(Listener, id) == 24,
               "event listener");

static void append_listener(Listener *listener)
{
    list_insert_tail(&listener->link, &events.handlers);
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
    head->next = head->previous = head;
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

static void event_abort(void)
{
    p33_reset();
}

static Listener *take_listener(void)
{
    ListHead *head = &events.handlers;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        Listener *listener = (Listener *)entry;
        if (listener->available) {
            interrupt_lock();
            entry->next->previous = entry->previous;
            entry->previous->next = entry->next;
            interrupt_unlock();
            return listener;
        }
    }
    return malloc(sizeof(Listener));
}

void event_register(uint8_t priority, EventHandler callback)
{
    if (!events.initialized && event_start())
        return;
    Listener *listener = take_listener();
    if (!listener)
        return;
    listener->context = NULL;
    listener->callback = callback;
    listener->mask = UINT8_MAX;
    listener->priority = priority;
    listener->task = task_current_name();
    if (!listener->task)
        event_abort();
    listener->available = listener->posting = 0;
    listener->id = runtime.jiffies;
    listener->id = crc16(listener, sizeof *listener);

    interrupt_lock();
    ListHead *head = &events.handlers;
    ListHead *pos = head->next;
    while (pos != head && ((Listener *)pos)->priority >= priority)
        pos = pos->next;
    if (pos == head)
        append_listener(listener);
    else
        list_insert_tail(&listener->link, pos);
    interrupt_unlock();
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
