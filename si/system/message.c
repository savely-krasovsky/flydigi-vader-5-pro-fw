#include "system/message.h"
#include "system/context.h"
#include "driver/p33.h"
#include "system/interrupt.h"
#include "system/mailbox.h"
#include "system/semaphore.h"
#include <stdarg.h>

enum {
    TYPE_MASK = 0xf00000,
    CALLBACK_PREFIX = 2,
    RESULT_POINTER = 1u << 8,
    NOTIFY = 1u << 9,
    ARGUMENT_VECTOR = 1u << 10,
};

typedef uint32_t (*Unary)(uint32_t);
typedef uint32_t (*Binary)(uint32_t, uint32_t);
typedef uint32_t (*Vector)(uint32_t, unsigned, uint32_t *);

MessageResult task_post(const char *name, uint32_t type, unsigned count, const uint32_t *args)
{
    return mailbox_send(name, type, count, args);
}

/* Callback words begin with a function and flags. Optional storage for the
 * return value and a completion semaphore follow the function arguments. */
static KERNEL_RAM(mailbox_receive) void dispatch(Message *message, unsigned length)
{
    uint32_t *words = message->arguments;
    unsigned flags = words[1];
    unsigned count = (uint8_t)flags;
    unsigned last = count;
    if (flags & RESULT_POINTER)
        last++;
    if (flags & NOTIFY)
        last++;
    last += CALLBACK_PREFIX;
    if (last >= length)
        return;

    uint32_t result;
    if (count == 1)
        result = ((Unary)words[0])(words[2]);
    else if (count == 2 && !(flags & ARGUMENT_VECTOR))
        result = ((Binary)words[0])(words[2], words[3]);
    else
        result = ((Vector)words[0])(words[2], count - 1, &words[3]);
    /* A callback can change its completion flags. Its original arity still
     * determines where the optional words start. */
    if (message->arguments[1] & RESULT_POINTER)
        *(uint32_t *)message->words[1 + CALLBACK_PREFIX + count++] = result;
    if (message->arguments[1] & NOTIFY)
        semaphore_post((Semaphore *)message->words[1 + CALLBACK_PREFIX + count]);
}

KERNEL_RAM(mailbox_receive) MessageResult mailbox_receive(Message *message)
{
    Task *task = task_current();
    Queue *queue;
    while (!(queue = mailbox_find(task)))
        task_delay(2);

    MessageHeader header;
    while (queue_receive(queue, &header, UINT32_MAX, true)) {
        critical_enter();
        if (!queue_count(queue)) {
            interrupt_unlock();
            continue;
        }
        queue_receive_irq(queue, &header);
        message->type = header.type;
        for (int i = 0; i < header.count; i++)
            queue_receive_irq(queue, &message->arguments[i]);
        interrupt_unlock();
        if ((message->type & TYPE_MASK) != MESSAGE_CALLBACK)
            return MESSAGE_RECEIVED;
        dispatch(message, 1 + header.count);
    }
    return MESSAGE_EMPTY;
}

MessageResult task_wait(Message *message)
{
    return mailbox_receive(message);
}

/* During queue rotation both readers consume the header and then at most
 * one message buffer, even if the stored length is larger. */
#define READ_RECORD(queue, header, words)                                                          \
    do {                                                                                           \
        Queue *const source = (queue);                                                             \
        queue_receive(source, &(header), 0, false);                                                \
        for (int i = 0; i < (header).count && (unsigned)i < MESSAGE_ARGUMENTS; i++)                \
            queue_receive(source, &(words)[i], 0, false);                                          \
    } while (0)

/* Cancelling a queued callback completes its result before signalling. */
#define CANCEL_CALLBACK(words, kind)                                                               \
    do {                                                                                           \
        uint32_t *const data = (words);                                                            \
        const uint32_t *flags = data + 1;                                                          \
        if (((kind) & TYPE_MASK) != MESSAGE_CALLBACK)                                              \
            break;                                                                                 \
        unsigned index = (uint8_t)*flags;                                                          \
        if (*flags & RESULT_POINTER)                                                               \
            *(uint32_t *)data[CALLBACK_PREFIX + index++] = -MESSAGE_NO_TASK;                       \
        if (*flags & NOTIFY)                                                                       \
            semaphore_post((Semaphore *)data[CALLBACK_PREFIX + index]);                            \
    } while (0)

void task_flush(void)
{
    critical_enter();
    Task *task = task_current();
    Queue *queue = task ? mailbox_find(task) : NULL;
    if (queue) {
        int remaining = queue_count(queue);
        while (remaining) {
            uint32_t words[MESSAGE_ARGUMENTS];
            MessageHeader header;
            READ_RECORD(queue, header, words);
            if (remaining <= header.count)
                p33_reset();
            remaining -= 1 + header.count;
            CANCEL_CALLBACK(words, header.type);
        }
    }
    interrupt_unlock();
}

MessageResult task_cancel(const char *name, uint32_t type)
{
    uint32_t words[MESSAGE_ARGUMENTS];
    MessageHeader header;
    Task *task = task_find(name);
    critical_enter();
    Queue *queue = mailbox_find(task);
    if (!queue) {
        interrupt_unlock();
        return MESSAGE_INVALID;
    }

    /* Rotate retained messages exactly once, preserving their order. */
    MessageResult result = MESSAGE_NOT_FOUND;
    unsigned remaining = queue_count(queue);
    while (remaining) {
        READ_RECORD(queue, header, words);
        remaining -= 1 + header.count;
        if (header.type != type) {
            queue_send(queue, &header);
            for (int i = 0; i < header.count; i++)
                queue_send(queue, &words[i]);
        } else {
            result = MESSAGE_OK;
            CANCEL_CALLBACK(words, type);
        }
    }
    interrupt_unlock();
    return result;
}

KERNEL_RAM(queue_irq) MessageResult task_post_user(const char *name, int count, ...)
{
    uint32_t arguments[8];
    va_list words;
    va_start(words, count);
    for (int i = 0; i < count; ++i)
        arguments[i] = va_arg(words, uint32_t);
    va_end(words);
    return mailbox_send(name, MESSAGE_USER, count, arguments);
}
