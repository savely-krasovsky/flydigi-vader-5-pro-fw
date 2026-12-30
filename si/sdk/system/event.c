#include "system/event.h"
#include "base/list.h"
#include "driver/cpu/br23/asm/crc16.h"
#include "system/malloc.h"
#include "kernel/interrupt.h"
#include "kernel/mailbox.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "kernel/tick.h"
#include "kernel/timer.h"
#include "kernel/trace.h"
#include "system/event_dispatch.h"
#include "system/event_hooks.h"
#include "system/event_registry.h"
#include "system/os/os_api.h"
#include <stdbool.h>
#include <string.h>

enum { KEY_LONG = 1, KEY_UP = 3 };

EventDispatcher events = {.filter_keys = 1, .timeout_ms = 40000};
static SystemEvent current_event;

/* After a long press, nothing else is posted for the key until it is up. */
static bool is_suppressed(const SystemEvent *event)
{
    bool suppressed = false;
    local_irq_disable();
    if (events.filter_keys | events.key_busy) {
        if (event->key.action == KEY_LONG) {
            events.suppressed_key = event->key.value;
            suppressed = true;
        } else if (event->key.action != KEY_UP && events.suppressed_key == event->key.value) {
            suppressed = true;
        } else {
            events.suppressed_key = NO_KEY;
        }
    }
    local_irq_enable();
    return suppressed;
}

void event_post(const SystemEvent *event)
{
    if (!events.queue && event_queue_create())
        return;
    if (event->type == EVENT_KEY && is_suppressed(event))
        return;
    /* A full ring still wakes the consumer. */
    if (cbuf_write(events.queue, (void *)event, sizeof *event) != sizeof *event)
        trace_caller();
    if (events.ready)
        os_sem_post(events.ready);
}

static void deliver(Listener *listener, OS_SEM *completion)
{
    enum { ARGUMENTS = 2, CALL_WORDS = CALLBACK_PREFIX + ARGUMENTS + 1, RETRY_TICKS = 2 };
    os_sem_create(completion, 0);
    int args[CALL_WORDS] = {
        (intptr_t)listener->callback, NOTIFY | ARGUMENTS,   (intptr_t)&current_event,
        (intptr_t)listener->context,  (intptr_t)completion,
    };
    while (!listener->available) {
        MessageResult result =
            os_taskq_post_type(listener->task, MESSAGE_CALLBACK | listener->id, CALL_WORDS, args);
        if (result == MESSAGE_FULL) {
            os_time_dly(RETRY_TICKS);
            continue;
        }
        if (result == MESSAGE_OK) {
            listener->posting = 0;
            if (os_sem_pend(completion, events.timeout_ms / TICK_MS) == OS_TIMEOUT)
                event_abort();
        }
        break;
    }
    listener->posting = 0;
}

/* Returns true if a hook has consumed the event. */
static bool run_hooks(void)
{
    for (const EventHook *hook = sys_event_handler_begin; hook < sys_event_handler_end; ++hook) {
        if (current_event.type & hook->types) {
            hook->callback(&current_event);
            if (current_event.consumed)
                return true;
        }
    }
    return false;
}

static bool matches_owner(const Listener *listener, const char *owner)
{
    return !owner || !strcmp(listener->task, owner);
}

/* Find the next listener that wants the event, from *next on. The caller holds
 * the interrupt lock. */
static Listener *next_listener(Listener **next, const char *owner)
{
    uint8_t type = current_event.type;
    bool any_task = !(events.selected_types & type) || events.broadcast;
    while ((ListHead *)*next != &events.handlers) {
        Listener *listener = *next;
        *next = (Listener *)listener->link.next;
        if (listener->available || !listener->callback || !(listener->mask & type))
            continue;
        if (any_task || matches_owner(listener, owner))
            return listener;
    }
    return NULL;
}

/* Frees completion. */
static void dispatch_event(OS_SEM *completion)
{
    current_event.consumed = 0;
    if (run_hooks()) {
        free(completion);
        return;
    }
    const char *owner = events.owner;
    local_irq_disable();
    Listener *next = (Listener *)events.handlers.next;
    Listener *listener;
    while ((listener = next_listener(&next, owner))) {
        listener->posting = 1;
        local_irq_enable();
        deliver(listener, completion);
        if (events.broadcast)
            current_event.consumed = 0;
        else if (current_event.consumed) {
            free(completion);
            return;
        }
        local_irq_disable();
        if (!owner && events.owner)
            owner = events.owner;
        /* The callback may have changed the list while it was unlocked. */
        if (listener->link.next != (ListHead *)next)
            next = (Listener *)listener->link.next;
    }
    free(completion);
    events.broadcast = 0;
    local_irq_enable();
}

void event_task(void *arg)
{
    (void)arg;
    OS_SEM *ready = malloc(sizeof *ready);
    if (!ready)
        event_abort();
    os_sem_create(ready, 0);
    events.ready = ready;
    for (;;) {
        local_irq_disable();
        if (!cbuf_read(events.queue, &current_event, sizeof current_event)) {
            local_irq_enable();
            os_sem_pend(events.ready, 0);
            continue;
        }
        if (current_event.type == EVENT_KEY)
            events.key_busy = 1;
        local_irq_enable();
        OS_SEM *completion = malloc(sizeof *completion);
        if (!completion)
            event_abort();
        dispatch_event(completion);
        local_irq_disable();
        if (current_event.type == EVENT_KEY)
            events.key_busy = 0;
        local_irq_enable();
    }
}

/* A free record of the pool, or a new one. */
static Listener *take_listener(void)
{
    ListHead *head = &events.handlers;
    ListHead *link = head->next;
    while (link != head && !((Listener *)link)->available)
        link = link->next;
    if (link == head)
        return malloc(sizeof(Listener));
    local_irq_disable();
    list_connect(link->next, link->previous);
    local_irq_enable();
    return (Listener *)link;
}

uint16_t register_sys_event_handler(int type, uint8_t priority, void *context,
                                    EventHandler callback)
{
    if (!events.initialized && event_start())
        return 0;
    ListHead *head = &events.handlers;
    Listener *listener = take_listener();
    if (!listener)
        return (uint16_t)NO_MEMORY;
    listener->context = context;
    listener->callback = callback;
    listener->mask = type;
    listener->priority = priority;
    listener->task = os_current_task();
    if (!listener->task)
        event_abort();
    listener->available = listener->posting = 0;
    /* The id only has to differ from the others. */
    listener->id = uptime_ticks();
    listener->id = CRC16(listener, sizeof *listener);

    local_irq_disable();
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
    local_irq_enable();
    return listener->id;
}
