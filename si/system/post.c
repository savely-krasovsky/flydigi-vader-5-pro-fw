#include "system/mailbox.h"
#include "system/scheduler_port.h"
#include <stdarg.h>

KERNEL_RAM(core)
MessageResult mailbox_send(const char *name, uint32_t type, unsigned count, const uint32_t *args)
{
    Task *task = task_find(name);
    if (!task)
        return MESSAGE_NO_TASK;
    critical_enter();
    Queue *queue = mailbox_find(task);
    if (!queue) {
        interrupt_unlock();
        return MESSAGE_NO_QUEUE;
    }

    MessageHeader header = {.count = count, .type = type};
    critical_enter();
    unsigned space = queue->capacity - queue->count;
    interrupt_unlock();
    if (space < 1 + count) {
        interrupt_unlock();
        return MESSAGE_FULL;
    }
    /* The interrupt API only sets this output. Mailbox posts always yield. */
    unsigned preempt;
    queue_send_irq(queue, &header, &preempt);
    for (int i = 0; i < (int)count; i++)
        queue_send_irq(queue, &args[i], &preempt);
    interrupt_unlock();
    PORT_YIELD();
    return MESSAGE_OK;
}

KERNEL_RAM(core) MessageResult task_post_user(const char *name, int count, ...)
{
    uint32_t arguments[8];
    va_list words;
    va_start(words, count);
    for (int i = 0; i < count; ++i)
        arguments[i] = va_arg(words, uint32_t);
    va_end(words);
    return mailbox_send(name, MESSAGE_USER, count, arguments);
}

MessageResult task_post(const char *name, uint32_t type, unsigned count, const uint32_t *args)
{
    return mailbox_send(name, type, count, args);
}
