#include "kernel/semaphore.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/queue.h"
#include "kernel/scheduler.h"

KERNEL_RAM(core) void semaphore_create(Semaphore *sem, unsigned count)
{
    /* SI initializes uxMessagesWaiting before publication, even above the post
     * limit. The Soundbox counting constructor asserts on such a count and
     * uxQueueMessagesSet opens a second interrupt window. */
    _Static_assert(offsetof(StaticSemaphore_t, uxDummy4) == 56, "BR23 uxMessagesWaiting");
    if (xQueueGenericCreateStatic(UINT8_MAX, 0, NULL, sem, queueQUEUE_TYPE_COUNTING_SEMAPHORE))
        sem->uxDummy4[0] = count;
}

KERNEL_RAM(core) WaitResult semaphore_wait(Semaphore *sem, unsigned ticks)
{
    if (interrupt_active())
        return WAIT_IN_INTERRUPT;
    if (!ticks)
        ticks = UINT32_MAX;
    return xQueueGenericReceive(sem, NULL, ticks, false) == pdPASS ? WAIT_OK : WAIT_TIMEOUT;
}

KERNEL_RAM(core) void semaphore_post(Semaphore *sem)
{
    if (!interrupt_active()) {
        xQueueGenericSend(sem, NULL, 0, queueSEND_TO_BACK);
        return;
    }
    /* SI also yields when the semaphore was already full. */
    xQueueGiveFromISR(sem, NULL);
    vPortYield();
}
