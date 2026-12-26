#include "system/event_queue.h"
#include "system/interrupt.h"
#include <string.h>

SystemEvent current_event;

void event_queue_init(EventQueue *queue, uint8_t *buffer)
{
    queue->used = 0;
    queue->reserved = 0;
    queue->begin = buffer;
    queue->read = buffer;
    queue->write = buffer;
    queue->pending = buffer;
    queue->end = buffer + EVENT_BUFFER_SIZE;
    queue->capacity = EVENT_BUFFER_SIZE;
    queue->lock = 0;
}

unsigned event_enqueue(EventQueue *queue, const SystemEvent *event)
{
    if (!queue)
        return 0;
    interrupt_lock();
    if (queue->capacity - queue->used < sizeof *event) {
        interrupt_unlock();
        return 0;
    }
    unsigned tail = queue->end - queue->write;
    if (tail < sizeof *event) {
        memcpy(queue->write, event, tail);
        memcpy(queue->begin, (const uint8_t *)event + tail, sizeof *event - tail);
        queue->write = queue->begin + (sizeof *event - tail);
    } else {
        memcpy(queue->write, event, sizeof *event);
        queue->write += sizeof *event;
    }
    queue->used += sizeof *event;
    queue->pending = queue->write;
    queue->reserved = queue->used;
    interrupt_unlock();
    return sizeof *event;
}

/* The event task is the only reader. It holds the interrupt lock while
 * copying into its shared dispatch record. */
unsigned event_dequeue(EventQueue *queue)
{
    if (!queue)
        return 0;
    if (queue->read >= queue->end)
        queue->read = queue->begin;
    if (queue->used < sizeof current_event) {
        memset(&current_event, 0, sizeof current_event);
        return 0;
    }
    unsigned first = queue->end - queue->read;
    if (first > sizeof current_event)
        first = sizeof current_event;
    memcpy(&current_event, queue->read, first);
    uint8_t *next = queue->read + first;
    if (first < sizeof current_event) {
        unsigned rest = sizeof current_event - first;
        memcpy((uint8_t *)&current_event + first, queue->begin, rest);
        next = queue->begin + rest;
    }
    interrupt_lock();
    queue->used -= sizeof current_event;
    queue->reserved -= sizeof current_event;
    queue->read = next;
    interrupt_unlock();
    return sizeof current_event;
}
