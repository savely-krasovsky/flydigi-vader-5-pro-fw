#ifndef SI_MAILBOX_H
#define SI_MAILBOX_H

#include "system/queue.h"
#include "system/message.h"

void mailbox_init(void);
Queue *mailbox_find(Task *task);
void mailbox_attach(Task *const *handle, int size);
void mailbox_detach(uintptr_t owner, Queue *queue);

MessageResult mailbox_send(const char *name, uint32_t type, unsigned count, const uint32_t *args);
MessageResult mailbox_receive(Message *message);

#endif
