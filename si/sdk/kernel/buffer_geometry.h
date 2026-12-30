#ifndef SI_BUFFER_GEOMETRY_H
#define SI_BUFFER_GEOMETRY_H

#include "kernel/buffer.h"
#include "kernel/interrupt.h"

/* A queue points past the leading guard. The payload immediately
 * follows this entry, even when the allocated block has a prefix. */
typedef struct {
    ListHead links;
    uint16_t size, offset;
    uint8_t references, channels;
    uint32_t end_guard;
    uintptr_t caller;
} BufferEntry;

typedef struct {
    uint32_t guard;
    BufferEntry entry;
} Buffer;

_Static_assert(sizeof(BufferEntry) == 24 && offsetof(Buffer, entry) == 4, "queue entry");
_Static_assert(sizeof(Buffer) == 28 && offsetof(Buffer, entry.size) == 12, "buffer header");
_Static_assert(offsetof(Buffer, entry.references) == 16 && offsetof(Buffer, entry.end_guard) == 20,
               "buffer bookkeeping");

/* What is missing to the next multiple of a power of two. */
static inline unsigned buffer_padding(unsigned size, unsigned alignment)
{
    unsigned remainder = size & (alignment - 1);
    return remainder ? alignment - remainder : 0;
}

/* A block starts with this gap, so that the payload is aligned behind the
 * header and the prefix of the pool. */
static inline unsigned buffer_gap(const BufferPool *pool)
{
    return buffer_padding(sizeof(Buffer) + pool->prefix, pool->alignment);
}

static inline unsigned buffer_allocation_size(const BufferPool *pool, unsigned length)
{
    unsigned size = sizeof(Buffer) + pool->prefix + buffer_gap(pool) + length;
    return size + buffer_padding(size, pool->alignment);
}

static inline unsigned buffer_count_packets(BufferPool *pool, unsigned length)
{
    local_irq_disable();
    unsigned size = buffer_allocation_size(pool, length);
    unsigned count = 0;
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next)
        count += ((FreeBlock *)entry)->size / size;
    local_irq_enable();
    return count;
}

#endif
