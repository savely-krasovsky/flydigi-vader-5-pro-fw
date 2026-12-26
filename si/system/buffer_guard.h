#ifndef SI_BUFFER_GUARD_H
#define SI_BUFFER_GUARD_H

#include "system/buffer_geometry.h"
#include "system/fault.h"

enum {
    POOL_MAGIC = 0x87654321,
    POOL_END = 0x98765432,
    BUFFER_MAGIC = 0x12345678,
    BUFFER_END = 0x23456789
};

/* A queued buffer belongs to the pool being walked. Only operations
 * starting from the payload need to recover its owner by displacement. */
#define BUFFER_OWNER(buffer) ((BufferPool *)((uint8_t *)(buffer) - (buffer)->entry.offset))

#define BUFFER_HEADER(item) ((Buffer *)((uint8_t *)(item) - offsetof(Buffer, entry)))

#define CHECK_HEADERS(pool, item)                                                                  \
    do {                                                                                           \
        if (BUFFER_HEADER(item)->guard != BUFFER_MAGIC || (item)->end_guard != BUFFER_END)         \
            buffer_fault();                                                                        \
        if ((pool)->guard != POOL_MAGIC || (pool)->end_guard != POOL_END)                          \
            buffer_fault();                                                                        \
    } while (0)

#endif
