#include "system/event.h"
#include "base/list.h"
#include "system/event_queue.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/semaphore.h"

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
    event_enqueue(events.queue, event);
    if (events.ready)
        semaphore_post(events.ready);
}
