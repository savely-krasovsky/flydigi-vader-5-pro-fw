#include "system/mailbox.h"
#include "base/list.h"
#include "system/heap.h"
#include "system/scheduler_port.h"
#include "system/semaphore.h"

typedef struct {
    ListHead link;
    Task *owner;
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

Queue *mailbox_find(Task *task)
{
    critical_enter();
    for (ListHead *link = mailboxes.next; link != &mailboxes; link = link->next) {
        Mailbox *mail = (Mailbox *)link;
        if (mail->owner == task) {
            interrupt_unlock();
            return &mail->queue;
        }
    }
    interrupt_unlock();
    return NULL;
}

void mailbox_attach(Task *task, unsigned size)
{
    Mailbox *mail = malloc(sizeof *mail + size);
    mail->owner = task;
    queue_init(size / sizeof *mail->words, sizeof *mail->words, (uint8_t *)mail->words,
               &mail->queue, QUEUE_TASK);
    critical_enter();
    ListHead *first = mailboxes.next;
    first->previous = &mail->link;
    mail->link.next = first;
    mail->link.previous = &mailboxes;
    mailboxes.next = &mail->link;
    interrupt_unlock();
}

void mailbox_detach(Queue *queue)
{
    queue_destroy(queue);
    critical_enter();
    for (ListHead *link = mailboxes.next; link != &mailboxes; link = link->next) {
        Mailbox *mail = (Mailbox *)link;
        if (&mail->queue == queue) {
            link->next->previous = link->previous;
            link->previous->next = link->next;
            link->next = link;
            link->previous = link;
            interrupt_unlock();
            free(mail);
            return;
        }
    }
    interrupt_unlock();
}

KERNEL_RAM(queue_irq)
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

    uint32_t header = (type << 8) | (uint8_t)count;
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
