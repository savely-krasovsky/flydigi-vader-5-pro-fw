#include "system/mailbox.h"
#include "system/heap.h"
#include "system/interrupt.h"

typedef struct MailLink MailLink;
struct MailLink {
    MailLink *next, *previous;
};

typedef struct {
    MailLink link;
    Task *owner;
    Queue queue;
    uint32_t words[];
} Mailbox;

_Static_assert(offsetof(Mailbox, queue) == 12 && offsetof(Mailbox, words) == 92, "task mailbox");

static MailLink mailboxes;

void mailbox_init(void)
{
    mailboxes.next = &mailboxes;
    mailboxes.previous = &mailboxes;
}

Queue *mailbox_find(Task *task)
{
    critical_enter();
    for (MailLink *link = mailboxes.next; link != &mailboxes; link = link->next) {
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
    MailLink *first = mailboxes.next;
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
    for (MailLink *link = mailboxes.next; link != &mailboxes; link = link->next) {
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
