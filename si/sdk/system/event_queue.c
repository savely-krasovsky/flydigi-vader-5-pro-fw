#include "system/event_queue.h"
#include "kernel/interrupt.h"
#include <stdbool.h>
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
    local_irq_disable();
    if (queue->capacity - queue->used < sizeof *event) {
        local_irq_enable();
        return 0;
    }
    unsigned tail = queue->end - queue->write;
    bool wraps = tail < sizeof *event;
    if (!wraps) {
        memcpy(queue->write, event, sizeof *event);
        queue->write += sizeof *event;
    } else {
        memcpy(queue->write, event, tail);
        memcpy(queue->begin, (const uint8_t *)event + tail, sizeof *event - tail);
        queue->write = queue->begin + (sizeof *event - tail);
    }
    queue->used += sizeof *event;
    queue->pending = queue->write;
    queue->reserved = queue->used;
    local_irq_enable();
    return sizeof *event;
}

/* The event task is the only reader. It holds the interrupt lock while
 * copying into its shared dispatch record. */
unsigned event_dequeue(EventQueue *queue)
{
    if (!queue)
        return 0;
    uint8_t *read = queue->read;
    unsigned used = queue->used;
    if (read >= queue->end)
        queue->read = read = queue->begin;
    if (used < sizeof current_event) {
        memset(&current_event, 0, sizeof current_event);
        return 0;
    }
    unsigned first = queue->end - read;
    if (first > sizeof current_event)
        first = sizeof current_event;
    memcpy(&current_event, read, first);
    uint8_t *next = read + first;
    unsigned rest = sizeof current_event - first;
    if (rest) {
        memcpy((uint8_t *)&current_event + first, queue->begin, rest);
        next = queue->begin + rest;
    }
    local_irq_disable();
    queue->used -= sizeof current_event;
    queue->reserved -= sizeof current_event;
    queue->read = next;
    local_irq_enable();
    return sizeof current_event;
}
