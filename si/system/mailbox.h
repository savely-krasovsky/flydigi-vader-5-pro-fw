#ifndef SI_MAILBOX_H
#define SI_MAILBOX_H

#include "system/queue.h"
#include "system/message.h"

/* BR23 stores the argument count in the low byte of each queue header. */
typedef struct {
    unsigned count : 8;
    unsigned type : 24;
} MessageHeader;

_Static_assert(sizeof(MessageHeader) == sizeof(uint32_t), "message header");

void mailbox_init(void);
Queue *mailbox_find(Task *task);
void mailbox_attach(Task *const *handle, int size);
void mailbox_detach(uintptr_t owner, Queue *queue);

MessageResult mailbox_send(const char *name, uint32_t type, unsigned count, const uint32_t *args);
MessageResult mailbox_receive(Message *message);

#endif
