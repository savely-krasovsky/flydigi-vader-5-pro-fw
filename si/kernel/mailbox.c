#include "kernel/mailbox.h"
#include "kernel/scheduler_state.h"
#include "kernel/heap.h"
#include "base/list.h"
#include "kernel/queue_irq.h"
#include "kernel/scheduler_port.h"
#include <stdarg.h>

typedef struct {
    ListHead link;
    uintptr_t owner; /* An address key remains valid after task teardown. */
    Queue queue;
    uint32_t words[];
} Mailbox;

_Static_assert(offsetof(Mailbox, queue) == 12 && offsetof(Mailbox, words) == 92, "task mailbox");

static ListHead mailboxes;

void mailbox_init(void)
{
    mailboxes.next = &mailboxes;
    mailboxes.previous = &mailboxes;
}

KERNEL_RAM(core) Queue *mailbox_find(Task *task)
{
    critical_enter();
    for (ListHead *link = mailboxes.next; link != &mailboxes; link = link->next) {
        Mailbox *mail = (Mailbox *)link;
        if (mail->owner == (uintptr_t)task) {
            interrupt_unlock();
            return &mail->queue;
        }
    }
    interrupt_unlock();
    return NULL;
}

KERNEL_RAM(core) void mailbox_attach(Task *const *handle, int size)
{
    Mailbox *mail = malloc(sizeof *mail + size);
    mail->owner = (uintptr_t)*handle;
    queue_init(size / (int)sizeof *mail->words, sizeof *mail->words, (uint8_t *)mail->words,
               &mail->queue, QUEUE_TASK);
    critical_enter();
    ListHead *first = mailboxes.next;
    first->previous = &mail->link;
    mail->link.next = first;
    mail->link.previous = &mailboxes;
    mailboxes.next = &mail->link;
    interrupt_unlock();
}

KERNEL_RAM(core) void mailbox_detach(uintptr_t owner, Queue *queue)
{
    queue_destroy(queue);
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
            interrupt_unlock();
            free(mail);
            return;
        }
    }
    interrupt_unlock();
}

KERNEL_RAM(core)
MessageResult mailbox_send(const char *name, uint32_t type, unsigned count, const void *args)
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
    const uint8_t *payload = args;
    for (int i = 0; i < (int)count; i++)
        queue_send_irq(queue, payload + i * sizeof(uint32_t), &preempt);
    interrupt_unlock();
    PORT_YIELD();
    return MESSAGE_OK;
}
