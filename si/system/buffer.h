#ifndef SI_BUFFER_H
#define SI_BUFFER_H

#include "base/list.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    ListHead links;
    unsigned size;
} FreeBlock;

_Static_assert(sizeof(FreeBlock) == 12 && offsetof(FreeBlock, size) == 8, "free block");

/* A pool lives at the head of the memory it manages. List nodes store
 * their displacement from this header, so no allocation needs a handle. */
typedef struct {
    uint32_t guard;
    ListHead queue;
    /* The first block's predecessor is this sentinel. Coalescing reads
     * the adjacent lock word as its size. It stays zero on this core. */
    union {
        struct {
            ListHead available;
            uint32_t lock;
        };
        FreeBlock free_anchor;
    };
    uint8_t alignment;
    uint16_t prefix;
    unsigned size;
    uintptr_t last;
    void *context;
    uint32_t end_guard;
} BufferPool;

_Static_assert(sizeof(BufferPool) == 44 && offsetof(BufferPool, available) == 12, "buffer pool");
_Static_assert(offsetof(BufferPool, lock) == 20 && offsetof(BufferPool, free_anchor.size) == 20,
               "free-list sentinel");
_Static_assert(offsetof(BufferPool, prefix) == 26 && offsetof(BufferPool, last) == 32,
               "pool geometry");

BufferPool *buffer_init(void *storage, unsigned size);
void *buffer_alloc(BufferPool *pool, unsigned length);
void buffer_inspect(BufferPool *pool);
void buffer_check(void *data);
void buffer_release(void *data);
void buffer_shrink(void *data, int length);
unsigned buffer_size(const void *data);
unsigned buffer_largest(BufferPool *pool);
void buffer_push(void *data);
void *buffer_pop(BufferPool *pool);

#endif
