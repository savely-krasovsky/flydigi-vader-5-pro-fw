#include "system/message.h"
#include "driver/p33.h"
#include "system/interrupt.h"
#include "system/mailbox.h"
#include "system/semaphore.h"
#include <stdarg.h>

enum {
    TYPE_MASK = 0xf00000,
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
static void complete(uint32_t *words, uint32_t value)
{
    unsigned index = 2 + (uint8_t)words[1];
    if (words[1] & RESULT_POINTER)
        *(uint32_t *)words[index++] = value;
    if (words[1] & NOTIFY)
        semaphore_post((Semaphore *)words[index]);
}

static void dispatch(uint32_t *words, unsigned length)
{
    unsigned flags = words[1];
    unsigned count = (uint8_t)flags;
    unsigned needed = 2 + count + !!(flags & RESULT_POINTER) + !!(flags & NOTIFY);
    if (needed > length)
        return;

    uint32_t result;
    if (count == 1)
        result = ((Unary)words[0])(words[2]);
    else if (count == 2 && !(flags & ARGUMENT_VECTOR))
        result = ((Binary)words[0])(words[2], words[3]);
    else
        result = ((Vector)words[0])(words[2], count - 1, &words[3]);
    complete(words, result);
}

MessageResult mailbox_receive(Message *message)
{
    Task *task = task_current();
    Queue *queue;
    while (!(queue = mailbox_find(task)))
        task_delay(2);

    uint32_t header;
    while (queue_receive(queue, &header, UINT32_MAX, true)) {
        critical_enter();
        if (!queue_count(queue)) {
            interrupt_unlock();
            continue;
        }
        queue_receive_irq(queue, &header);
        message->type = header >> 8;
        for (unsigned i = 0; i < (uint8_t)header; i++)
            queue_receive_irq(queue, &message->arguments[i]);
        interrupt_unlock();
        if ((message->type & TYPE_MASK) != MESSAGE_CALLBACK)
            return MESSAGE_RECEIVED;
        dispatch(message->arguments, (uint8_t)header);
    }
    return MESSAGE_EMPTY;
}

MessageResult task_wait(Message *message)
{
    return mailbox_receive(message);
}

static unsigned read_message(Queue *queue, Message *message)
{
    uint32_t header;
    queue_receive(queue, &header, 0, false);
    message->type = header >> 8;
    unsigned count = (uint8_t)header;
    for (unsigned i = 0; i < MESSAGE_ARGUMENTS && i < count; i++)
        queue_receive(queue, &message->arguments[i], 0, false);
    return count;
}

void task_flush(void)
{
    critical_enter();
    Task *task = task_current();
    Queue *queue = task ? mailbox_find(task) : NULL;
    if (queue) {
        unsigned remaining = queue_count(queue);
        while (remaining) {
            Message message;
            unsigned count = read_message(queue, &message);
            if (remaining <= count)
                p33_reset();
            remaining -= 1 + count;
            if ((message.type & TYPE_MASK) == MESSAGE_CALLBACK)
                complete(message.arguments, -MESSAGE_NO_TASK);
        }
    }
    interrupt_unlock();
}

MessageResult task_cancel(const char *name, uint32_t type)
{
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
        Message message;
        unsigned count = read_message(queue, &message);
        remaining -= 1 + count;
        if (message.type != type) {
            uint32_t header = (message.type << 8) | count;
            queue_send(queue, &header);
            for (unsigned i = 0; i < count; i++)
                queue_send(queue, &message.arguments[i]);
        } else {
            result = MESSAGE_OK;
            if ((type & TYPE_MASK) == MESSAGE_CALLBACK)
                complete(message.arguments, -MESSAGE_NO_TASK);
        }
    }
    interrupt_unlock();
    return result;
}

MessageResult task_post_user(const char *name, int count, ...)
{
    uint32_t arguments[8];
    va_list words;
    va_start(words, count);
    for (int i = 0; i < count; ++i)
        arguments[i] = va_arg(words, uint32_t);
    va_end(words);
    return mailbox_send(name, MESSAGE_USER, count, arguments);
}
