#include "kernel/message.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/mailbox.h"
#include "kernel/semaphore.h"
#include "kernel/task.h"
#include "system/os/os_api.h"
#include <stdarg.h>

/* Take a message from the queue. Words that do not fit stay in it. */
static KERNEL_RAM(core) void take_message(Queue *queue, MessageHeader *header, uint32_t *words)
{
    xQueueGenericReceive(queue, header, 0, false);
    for (int i = 0; i < header->count && i < MESSAGE_ARGUMENTS; i++)
        xQueueGenericReceive(queue, &words[i], 0, false);
}

/* Give the sender of a callback an error, and wake it. */
static KERNEL_RAM(core) void cancel_callback(const uint32_t *words, uint32_t type)
{
    if ((type & TYPE_MASK) != MESSAGE_CALLBACK)
        return;
    const uint32_t *flags = words + 1;
    /* NOLINTNEXTLINE(clang-analyzer-core.uninitialized.Assign): a callback has flags */
    unsigned index = (uint8_t)*flags;
    if (*flags & RESULT_POINTER)
        *(uint32_t *)words[CALLBACK_PREFIX + index++] = -MESSAGE_NO_TASK;
    if (*flags & NOTIFY)
        semaphore_post((Semaphore *)words[CALLBACK_PREFIX + index]);
}

KERNEL_RAM(core)
int os_taskq_post_type(const char *name, int type, int argc, int *argv)
{
    return mailbox_send(name, type, argc, argv);
}

KERNEL_RAM(core) void task_flush(void)
{
    critical_enter();
    Task *task = xTaskGetCurrentTaskHandle();
    Queue *queue = task ? mailbox_find(task) : NULL;
    if (queue) {
        int remaining = (int)uxQueueMessagesWaiting(queue);
        while (remaining) {
            uint32_t words[MESSAGE_ARGUMENTS];
            MessageHeader header;
            take_message(queue, &header, words);
            if (remaining <= header.count)
                p33_soft_reset();
            remaining -= 1 + header.count;
            cancel_callback(words, header.type);
        }
    }
    local_irq_enable();
}

KERNEL_RAM(core) MessageResult task_cancel(const char *name, uint32_t type)
{
    uint32_t words[MESSAGE_ARGUMENTS];
    MessageHeader header;
    Task *task = task_find(name);
    critical_enter();
    Queue *queue = mailbox_find(task);
    if (!queue) {
        local_irq_enable();
        return MESSAGE_INVALID;
    }

    /* Rotate retained messages exactly once, preserving their order. */
    MessageResult result = MESSAGE_NOT_FOUND;
    unsigned remaining = uxQueueMessagesWaiting(queue);
    while (remaining) {
        take_message(queue, &header, words);
        remaining -= 1 + header.count;
        if (header.type != type) {
            xQueueGenericSend(queue, &header, 0, queueSEND_TO_BACK);
            for (int i = 0; i < header.count; i++)
                xQueueGenericSend(queue, &words[i], 0, queueSEND_TO_BACK);
        } else {
            result = MESSAGE_OK;
            cancel_callback(words, type);
        }
    }
    local_irq_enable();
    return result;
}

KERNEL_RAM(core) MessageResult task_wait(void *message)
{
    return mailbox_receive(message);
}

KERNEL_RAM(core) MessageResult task_post_user(const char *name, int count, ...)
{
    uint32_t arguments[MESSAGE_USER_ARGUMENTS];
    va_list words;
    va_start(words, count);
    for (int i = 0; i < count; ++i)
        arguments[i] = va_arg(words, uint32_t);
    va_end(words);
    return mailbox_send(name, MESSAGE_USER, count, arguments);
}
