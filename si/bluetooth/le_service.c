#include "bluetooth/le_service.h"
#include "kernel/interrupt.h"
#include "kernel/task_timer.h"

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
