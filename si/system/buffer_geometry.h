#ifndef SI_BUFFER_GEOMETRY_H
#define SI_BUFFER_GEOMETRY_H

#include "system/buffer.h"
#include "system/interrupt.h"

typedef struct {
    ListHead links;
    unsigned size;
} FreeBlock;

typedef struct {
    uint32_t guard;
    ListHead links;
    uint16_t size, offset;
    uint8_t references, channels;
    uint32_t end_guard;
    uintptr_t caller;
} Buffer;

_Static_assert(sizeof(FreeBlock) == 12 && offsetof(FreeBlock, size) == 8, "free block");
_Static_assert(sizeof(Buffer) == 28 && offsetof(Buffer, size) == 12, "buffer header");
_Static_assert(offsetof(Buffer, references) == 16 && offsetof(Buffer, end_guard) == 20,
               "buffer bookkeeping");

/* The pool rounds the header (including its optional prefix) and
 * then the complete packet. Both padding steps consume pool space. */
static inline unsigned buffer_allocation_size(const BufferPool *pool, unsigned length)
{
    unsigned header = sizeof(Buffer) + pool->prefix;
    unsigned alignment = pool->alignment;
    unsigned remainder = header & (alignment - 1);
    if (remainder)
        header += alignment - remainder;
    unsigned size = header + length;
    remainder = size & (alignment - 1);
    if (remainder)
        size += alignment - remainder;
    return size;
}

static inline unsigned buffer_count_packets(BufferPool *pool, unsigned length)
{
    interrupt_lock();
    unsigned size = buffer_allocation_size(pool, length);
    unsigned count = 0;
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next)
        count += ((FreeBlock *)entry)->size / size;
    interrupt_unlock();
    return count;
}

#endif
