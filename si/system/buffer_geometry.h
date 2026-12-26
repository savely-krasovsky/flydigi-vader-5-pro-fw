#ifndef SI_BUFFER_GEOMETRY_H
#define SI_BUFFER_GEOMETRY_H

#include "system/buffer.h"
#include "system/interrupt.h"

/* In the BR23 LBUF section the size and RX capacity queries are
 * consecutive. Packet accounting uses both through the pool API. */
#define BUFFER_QUERY_CODE __attribute__((section(".text.system.lbuf.query")))

typedef struct {
    ListHead links;
    unsigned size;
} FreeBlock;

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

_Static_assert(sizeof(FreeBlock) == 12 && offsetof(FreeBlock, size) == 8, "free block");
_Static_assert(sizeof(BufferEntry) == 24 && offsetof(Buffer, entry) == 4, "queue entry");
_Static_assert(sizeof(Buffer) == 28 && offsetof(Buffer, entry.size) == 12, "buffer header");
_Static_assert(offsetof(Buffer, entry.references) == 16 && offsetof(Buffer, entry.end_guard) == 20,
               "buffer bookkeeping");

/* The pool rounds the header (including its optional prefix) and
 * then the complete packet. Both padding steps consume pool space. */
static inline BUFFER_QUERY_CODE unsigned buffer_allocation_size(const BufferPool *pool,
                                                                unsigned length)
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

static inline BUFFER_QUERY_CODE unsigned buffer_count_packets(BufferPool *pool, unsigned length)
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
