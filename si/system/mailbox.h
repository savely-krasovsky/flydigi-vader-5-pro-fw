#ifndef SI_MAILBOX_H
#define SI_MAILBOX_H

#include "system/queue.h"

void mailbox_init(void);
Queue *mailbox_find(Task *task);
void mailbox_attach(Task *task, unsigned size);
void mailbox_detach(Queue *queue);

#endif
