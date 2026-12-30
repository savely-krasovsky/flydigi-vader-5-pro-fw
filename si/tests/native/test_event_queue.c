/* The ring of system events. Its size is no multiple of an event, so that the
 * records wrap around the end at every offset. */
#include "kernel/interrupt.h"
#include "system/event_queue.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { CAPACITY = EVENT_BUFFER_SIZE / sizeof(SystemEvent), GUARD = 0xa5 };

static struct {
    uint8_t before[8], ring[EVENT_BUFFER_SIZE], after[8];
} memory;
static int depth;

void local_irq_disable(void)
{
    ++depth;
}

void local_irq_enable(void)
{
    assert(depth-- > 0);
}

static EventQueue empty_queue(void)
{
    EventQueue queue;
    memset(&memory, GUARD, sizeof memory);
    event_queue_init(&queue, memory.ring);
    return queue;
}

static SystemEvent numbered(unsigned number)
{
    SystemEvent event;
    uint8_t *bytes = (uint8_t *)&event;
    for (unsigned i = 0; i < sizeof event; ++i)
        bytes[i] = number + 7 * i;
    return event;
}

static void expect_next(EventQueue *queue, unsigned number)
{
    SystemEvent expected = numbered(number);
    assert(event_dequeue(queue) == sizeof expected);
    assert(!memcmp(&current_event, &expected, sizeof expected));
    assert(depth == 0);
}

static void put(EventQueue *queue, unsigned number)
{
    SystemEvent event = numbered(number);
    assert(event_enqueue(queue, &event) == sizeof event && depth == 0);
}

static void check_empty(void)
{
    EventQueue queue = empty_queue();
    current_event = numbered(1);
    assert(event_dequeue(&queue) == 0);
    /* The task looks at the record even when there is none. */
    SystemEvent none;
    memset(&none, 0, sizeof none);
    assert(!memcmp(&current_event, &none, sizeof none));
    assert(event_dequeue(NULL) == 0 && event_enqueue(NULL, &none) == 0);
}

static void check_full(void)
{
    EventQueue queue = empty_queue();
    for (unsigned i = 0; i < CAPACITY; ++i)
        put(&queue, i);
    SystemEvent late = numbered(99);
    assert(event_enqueue(&queue, &late) == 0 && depth == 0);
    for (unsigned i = 0; i < CAPACITY; ++i)
        expect_next(&queue, i);
    assert(event_dequeue(&queue) == 0);
}

static void check_wrapping(void)
{
    EventQueue queue = empty_queue();
    unsigned written = 0, read = 0;
    for (unsigned round = 0; round < 3 * EVENT_BUFFER_SIZE; ++round) {
        for (unsigned i = 0; i < 1 + round % CAPACITY; ++i)
            put(&queue, written++);
        while (read < written)
            expect_next(&queue, read++);
    }
    for (unsigned i = 0; i < sizeof memory.before; ++i)
        assert(memory.before[i] == GUARD && memory.after[i] == GUARD);
}

int main(void)
{
    check_empty();
    check_full();
    check_wrapping();
    puts("Event order, a full ring and wrapping passed");
}
