#ifndef SI_MAILBOX_H
#define SI_MAILBOX_H

#include "kernel/message.h"
#include "system/os/os_api.h"

typedef struct Task Task;

typedef struct {
    unsigned count : 8;
    unsigned type : 24;
} MessageHeader;

_Static_assert(sizeof(MessageHeader) == sizeof(uint32_t), "message header");

/* The part of a type that tells a callback from a message of the application. */
enum { TYPE_MASK = 0xf00000 };

/* The second word of a callback has the count of the arguments in its low
 * byte, then these flags. The addresses of a result and of a semaphore can
 * follow the arguments. */
enum { RESULT_POINTER = 1u << 8, NOTIFY = 1u << 9, ARGUMENT_VECTOR = 1u << 10 };

/* The function and the flags. */
enum { CALLBACK_PREFIX = 2 };

void mailbox_init(void);
OS_QUEUE *mailbox_find(Task *task);
void mailbox_attach(Task *const *handle, int size);
void mailbox_detach(uintptr_t owner, OS_QUEUE *queue);

MessageResult mailbox_send(const char *name, uint32_t type, unsigned count, const void *args);
MessageResult mailbox_receive(void *buffer);

#endif
