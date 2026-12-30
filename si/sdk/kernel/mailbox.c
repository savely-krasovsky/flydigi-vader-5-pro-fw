#include "kernel/mailbox.h"
#include "base/list.h"
#include "system/malloc.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "system/os/os_api.h"

typedef struct {
    ListHead link;
    uintptr_t owner; /* the address of the task, which may be gone */
    OS_QUEUE queue;
    uint32_t words[];
} Mailbox;

_Static_assert(offsetof(Mailbox, queue) == 12 && offsetof(Mailbox, words) == 92, "task mailbox");

static ListHead mailboxes;

KERNEL_RAM(core) void mailbox_init(void)
{
    mailboxes.next = &mailboxes;
    mailboxes.previous = &mailboxes;
}

KERNEL_RAM(core) OS_QUEUE *mailbox_find(TaskHandle_t task)
{
    critical_enter();
    for (ListHead *link = mailboxes.next; link != &mailboxes; link = link->next) {
        Mailbox *mail = (Mailbox *)link;
        if (mail->owner == (uintptr_t)task) {
            local_irq_enable();
            return &mail->queue;
        }
    }
    local_irq_enable();
    return NULL;
}

KERNEL_RAM(core) void mailbox_attach(const TaskHandle_t *handle, int size)
{
    Mailbox *mail = malloc(sizeof *mail + size);
    mail->owner = (uintptr_t)*handle;
    xQueueCreateStatic(size / (int)sizeof *mail->words, sizeof *mail->words, (uint8_t *)mail->words,
                       &mail->queue);
    critical_enter();
    ListHead *first = mailboxes.next;
    first->previous = &mail->link;
    mail->link.next = first;
    mail->link.previous = &mailboxes;
    mailboxes.next = &mail->link;
    local_irq_enable();
}

KERNEL_RAM(core) void mailbox_detach(uintptr_t owner, OS_QUEUE *queue)
{
    vQueueDelete(queue);
    critical_enter();
    for (ListHead *link = mailboxes.next; link != &mailboxes; link = link->next) {
        Mailbox *mail = (Mailbox *)link;
        if (mail->owner == owner) {
            ListHead *previous = link->previous;
            ListHead *next = link->next;
            next->previous = previous;
            previous->next = next;
            link->next = link;
            link->previous = link;
            local_irq_enable();
            free(mail);
            return;
        }
    }
    local_irq_enable();
}

KERNEL_RAM(core)
MessageResult mailbox_send(const char *name, uint32_t type, unsigned count, const void *args)
{
    TaskHandle_t task = xTaskGetHandle(name);
    if (!task)
        return MESSAGE_NO_TASK;
    critical_enter();
    OS_QUEUE *queue = mailbox_find(task);
    if (!queue) {
        local_irq_enable();
        return MESSAGE_NO_QUEUE;
    }

    MessageHeader header = {.count = count, .type = type};
    unsigned space = uxQueueSpacesAvailable(queue);
    if (space < 1 + count) {
        local_irq_enable();
        return MESSAGE_FULL;
    }
    xQueueSendToBackFromISR(queue, &header, NULL);
    const uint8_t *payload = args;
    for (int i = 0; i < (int)count; i++)
        xQueueSendToBackFromISR(queue, payload + i * sizeof(uint32_t), NULL);
    local_irq_enable();
    vPortYield();
    return MESSAGE_OK;
}

typedef uint32_t (*Unary)(uint32_t);
typedef uint32_t (*Binary)(uint32_t, uint32_t);
typedef uint32_t (*Vector)(uint32_t, unsigned, uint32_t *);

static KERNEL_RAM(core) void dispatch(uint32_t *message, unsigned length)
{
    uint32_t *words = message + 1;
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
    /* The callback can change its flags, but not the place of these words. */
    if (words[1] & RESULT_POINTER)
        *(uint32_t *)message[1 + CALLBACK_PREFIX + count++] = result;
    if (words[1] & NOTIFY)
        os_sem_post((OS_SEM *)message[1 + CALLBACK_PREFIX + count]);
}

KERNEL_RAM(core) MessageResult mailbox_receive(void *buffer)
{
    /* A new task can run before os_task_create() has made its queue. */
    enum { ATTACH_POLL_TICKS = 2 };
    uint32_t *message = buffer;
    TaskHandle_t task = xTaskGetCurrentTaskHandle();
    OS_QUEUE *queue;
    while (!(queue = mailbox_find(task)))
        os_time_dly(ATTACH_POLL_TICKS);

    MessageHeader header;
    while (xQueuePeek(queue, &header, portMAX_DELAY)) {
        critical_enter();
        if (!uxQueueMessagesWaiting(queue)) {
            local_irq_enable();
            continue;
        }
        xQueueReceiveFromISR(queue, &header, NULL);
        message[0] = header.type;
        for (int i = 0; i < header.count; i++)
            xQueueReceiveFromISR(queue, &message[1 + i], NULL);
        local_irq_enable();
        if ((message[0] & TYPE_MASK) != MESSAGE_CALLBACK)
            return MESSAGE_RECEIVED;
        dispatch(message, 1 + header.count);
    }
    return MESSAGE_EMPTY;
}
