#include "system/task_timer.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/message.h"
#include "system/task_config.h"
#include "system/timer_list.h"

#pragma code_seg(".text.system.timer")
/* Cancellation waits for an in-flight post, then removes the queued
 * callback. The timer task releases the record on its next pass. */
void timer_cancel_pending(uint16_t id)
{
    interrupt_lock();
    ListHead *head = &runtime.timers.normal;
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
    task_cancel(name ? name : catalog.core_name, MESSAGE_CALLBACK | id);
    semaphore_post(&controller.timer_ready);
}

void timer_cancel_once(uint16_t id)
{
    timer_cancel_pending(id);
}
