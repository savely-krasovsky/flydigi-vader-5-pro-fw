#ifndef SI_MESSAGE_H
#define SI_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

enum { MESSAGE_ARGUMENTS = 12 };
typedef enum {
    MESSAGE_OK = 0,
    MESSAGE_NO_QUEUE = 4,
    MESSAGE_RECEIVED = 13,
    MESSAGE_NO_TASK = 14,
    MESSAGE_FULL = 21,
    MESSAGE_EMPTY = 22,
    MESSAGE_NOT_FOUND = 23,
    MESSAGE_INVALID = 24
} MessageResult;

typedef union {
    struct {
        uint32_t type;
        uint32_t arguments[MESSAGE_ARGUMENTS];
    };
    uint32_t words[MESSAGE_ARGUMENTS + 1];
} Message;

_Static_assert(sizeof(Message) == 52 && offsetof(Message, arguments) == 4, "task message");

/* The buffer of a task that receives messages. */
typedef union {
    int words[32];
    Message message;
} TaskInbox;

_Static_assert(sizeof(TaskInbox) == 128 && offsetof(TaskInbox, message) == 0 &&
                   offsetof(TaskInbox, words) == 0,
               "SDK task inbox");

/* Receive the type followed by the posted argument words. Each task
 * provides a word-aligned inbox large enough for its own messages. */
MessageResult task_wait(void *message);
void task_flush(void);

#endif
