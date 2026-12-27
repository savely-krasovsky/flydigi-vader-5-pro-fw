#ifndef SI_MESSAGE_H
#define SI_MESSAGE_H

#include "system/task.h"

enum { MESSAGE_ARGUMENTS = 12, MESSAGE_USER = 0x100000, MESSAGE_CALLBACK = 0x300000 };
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

/* Messages expose both the application payload and the full word frame.
 * The callback ABI counts words from the beginning of the frame. */
typedef union {
    struct {
        uint32_t type;
        uint32_t arguments[MESSAGE_ARGUMENTS];
    };
    uint32_t words[MESSAGE_ARGUMENTS + 1];
} Message;

_Static_assert(sizeof(Message) == 52 && offsetof(Message, arguments) == 4, "task message");

/* The SDK application and update tasks use a 32-word receive buffer.
 * Only the message prefix is interpreted by the dispatcher. */
typedef union {
    uint32_t words[32];
    Message message;
} TaskInbox;

_Static_assert(sizeof(TaskInbox) == 128 && offsetof(TaskInbox, message) == 0 &&
                   offsetof(TaskInbox, words) == 0,
               "SDK task inbox");

/* User messages here carry up to eight machine words. */
MessageResult task_post_user(const char *name, int count, ...);
/* count is in words. The queue copies their bytes without interpreting them. */
MessageResult task_post(const char *name, uint32_t type, unsigned count, const void *args);
/* Receive the type followed by the posted argument words. Each task
 * provides a word-aligned inbox large enough for its own messages. */
MessageResult application_wait(void *message);
MessageResult task_wait(void *message);
MessageResult task_cancel(const char *name, uint32_t type);
void task_flush(void);

#endif
