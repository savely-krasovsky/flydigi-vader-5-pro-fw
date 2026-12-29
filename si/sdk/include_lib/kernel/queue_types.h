#ifndef SI_QUEUE_TYPES_H
#define SI_QUEUE_TYPES_H

#include <stddef.h>
#include <stdint.h>

/* Statically allocated semaphores contain two wait lists. The kernel owns
 * their links and the queue state. */
typedef struct ListLink ListLink;

/* The sentinel has links and a sort key but no owner. */
struct ListLink {
    uint32_t key;
    ListLink *next, *previous;
};

typedef struct {
    unsigned count;
    ListLink *cursor;
    ListLink end;
} TaskList;

typedef struct Queue {
    uint8_t *head;
    union {
        uint8_t *end;
        struct Task *holder;
    };
    uint8_t *write;
    union {
        uint8_t *last_read;
        unsigned recursion;
    };
    TaskList senders, receivers;
    volatile unsigned count;
    unsigned capacity, item_size;
    volatile int8_t read_lock, write_lock;
    uint8_t is_static;
    unsigned trace_id;
    uint8_t type;
} Queue;

typedef enum { WAIT_OK, WAIT_IN_INTERRUPT = 3, WAIT_TIMEOUT = 11 } WaitResult;

#endif
