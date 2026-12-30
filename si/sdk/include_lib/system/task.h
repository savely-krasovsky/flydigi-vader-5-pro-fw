#ifndef SI_SYSTEM_TASK_H
#define SI_SYSTEM_TASK_H

#include <stddef.h>
#include <stdint.h>

struct task_info {
    const char *name;
    uint8_t prio;
    uint16_t stack_size; /* Stack depth in 32-bit words. */
    uint16_t qsize;      /* Mailbox capacity in bytes, zero for no mailbox. */
};

_Static_assert(sizeof(struct task_info) == 12 && offsetof(struct task_info, name) == 0 &&
                   offsetof(struct task_info, prio) == 4 &&
                   offsetof(struct task_info, stack_size) == 6 &&
                   offsetof(struct task_info, qsize) == 8,
               "BR23 task table");

/* Each application ends its task table with a null name. */
extern const struct task_info task_info_table[];

int task_create(void (*entry)(void *), void *arg, const char *name);
int task_kill(const char *name);

#endif
