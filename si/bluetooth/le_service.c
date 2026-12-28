#include "bluetooth/le_service.h"
#include "kernel/heap.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/task_timer.h"
#include "kernel/trace.h"
#include <string.h>

void le_add_tail(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
}

void le_timer_cancel(unsigned timer)
{
    timer_cancel_once(timer);
}

void le_count_sent(volatile unsigned *count)
{
    critical_enter();
    ++*count;
    interrupt_unlock();
}

void le_consume_sent(volatile unsigned *count)
{
    critical_enter();
    --*count;
    interrupt_unlock();
}

/* The low-level allocator zeroes every object. The link layer also
 * checks the returned pointer before exposing it to its clients. */
void *le_allocate(unsigned size)
{
    void *data = malloc(size);
    if (!data) {
        trace_caller();
        cpu_assert_debug();
        for (;;) {
        }
    }
    memset(data, 0, size);
    return data;
}

void *le_alloc_checked(unsigned size)
{
    void *memory = le_allocate(size);
    if (!memory) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return memory;
}

/* Radio slots and the accept list release storage directly. The link
 * layer uses the same allocator through its service entry point. */
void le_release(void *data)
{
    free(data);
}

void le_free(void *memory)
{
    le_release(memory);
}
