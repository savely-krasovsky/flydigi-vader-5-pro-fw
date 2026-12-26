#ifndef SI_BUFFER_H
#define SI_BUFFER_H

#include "base/list.h"
#include <stddef.h>
#include <stdint.h>

/* A pool lives at the head of the memory it manages. List nodes store
 * their displacement from this header, so no allocation needs a handle. */
typedef struct {
    uint32_t guard;
    ListHead queue, available;
    uint32_t lock;
    uint8_t alignment;
    uint16_t prefix;
    unsigned size;
    uintptr_t last;
    void *context;
    uint32_t end_guard;
} BufferPool;

_Static_assert(sizeof(BufferPool) == 44 && offsetof(BufferPool, available) == 12, "buffer pool");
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
unsigned buffer_capacity(BufferPool *pool, unsigned length);
void buffer_push(void *data);
void *buffer_pop(BufferPool *pool);

#endif
