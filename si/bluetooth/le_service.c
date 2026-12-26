#include "bluetooth/le_service.h"
#include "bluetooth/le_link.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "system/task_timer.h"

/* The link layer treats allocation failure as fatal and uses word-sized
 * handles for the kernel's 16-bit task timer identifiers. */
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

void le_add_tail(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
}

void le_free(void *memory)
{
    le_release(memory);
}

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
