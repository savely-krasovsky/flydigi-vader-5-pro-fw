#include "sdk/btctrler/le_service.h"
#include "kernel/assert.h"
#include "kernel/fault.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "kernel/task_timer.h"
#include "kernel/trace.h"
#include <string.h>

void le_add_tail(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
}

/* The kernel's 16-bit timer handles are full words in the link layer. */
unsigned le_timer_start(unsigned ms, TimerCallback callback)
{
    return timer_add(NULL, callback, ms);
}

void le_timer_bind(unsigned timer, void *argument)
{
    timer_set_argument(timer, argument);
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

void *le_allocate(unsigned size)
{
    void *data = malloc(size);
    if (!data) {
        trace_caller();
        cpu_assert_debug();
    }
    memset(data, 0, size);
    return data;
}

void *le_alloc_checked(unsigned size)
{
    void *memory = le_allocate(size);
    BR23_ASSERT(memory);
    return memory;
}

void le_release(void *data)
{
    free(data);
}

void le_free(void *memory)
{
    le_release(memory);
}
