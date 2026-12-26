#include "system/mailbox.h"
#include "base/list.h"
#include "system/heap.h"
#include "system/scheduler_port.h"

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

KERNEL_RAM(task_init) void mailbox_attach(Task *const *handle, int size)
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

KERNEL_RAM(task_delete) void mailbox_detach(uintptr_t owner, Queue *queue)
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
