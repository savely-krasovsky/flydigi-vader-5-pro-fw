#include "kernel/interrupt.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "kernel/task_timer.h"
#include "kernel/timer_clock_state.h"
#include "kernel/timer_list.h"
#include "kernel/timer_queues.h"

/* Cancellation waits for an in-flight post, then removes the queued
 * callback. The timer task releases the record on its next pass. */
void timer_cancel_pending(uint16_t id)
{
    interrupt_lock();
    ListHead *head = &timer_queues.normal;
    for (ListHead *link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (timer->id != id)
            continue;
        interrupt_unlock();
        while (timer->posting)
            task_delay(1);
        interrupt_lock();
        timer->cancelled = 1;
        break;
    }
    interrupt_unlock();
    const char *name = task_current_name();
    task_cancel(name ? name : core_name, MESSAGE_CALLBACK | id);
    semaphore_post(&timer_clock.ready);
}

void timer_cancel_once(uint16_t id)
{
    timer_cancel_pending(id);
}
