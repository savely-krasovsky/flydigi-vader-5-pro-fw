#include "system/buffer.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include <stdbool.h>

enum {
    POOL_MAGIC = 0x87654321,
    POOL_END = 0x98765432,
    BUFFER_MAGIC = 0x12345678,
    BUFFER_END = 0x23456789,
    BUFFER_RELEASED = 0x01234567,
    CHANNEL = 1
};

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

static unsigned padding(unsigned value, unsigned alignment)
{
    unsigned remainder = value & (alignment - 1);
    return remainder ? alignment - remainder : 0;
}

static unsigned overhead(const BufferPool *pool)
{
    unsigned header = sizeof(Buffer) + pool->prefix;
    return header + padding(header, pool->alignment);
}

static unsigned allocation_size(const BufferPool *pool, unsigned length)
{
    unsigned size = overhead(pool) + length;
    return size + padding(size, pool->alignment);
}

static void clear_link(ListHead *link)
{
    link->next = link;
    link->previous = link;
}

static void join_links(ListHead *next, ListHead *previous)
{
    next->previous = previous;
    previous->next = next;
}

static void unlink(ListHead *entry)
{
    join_links(entry->next, entry->previous);
}

/* The library uses the PI32v2 trigger instruction on a corrupt list.
 * Keep this separate from a bad header, which requests a P33 reset. */
static bool in_pool(const BufferPool *pool, const void *block)
{
    return (uintptr_t)block > (uintptr_t)pool && (uintptr_t)block <= (uintptr_t)pool + pool->size;
}

static void *prepare_buffer(BufferPool *pool, Buffer *buffer, unsigned size)
{
    buffer->size = size;
    buffer->offset = (uintptr_t)buffer - (uintptr_t)pool;
    buffer->channels = 0;
    buffer->references = 1;
    buffer->guard = BUFFER_MAGIC;
    buffer->end_guard = BUFFER_END;
    clear_link(&buffer->links);
    return buffer + 1;
}

static BufferPool *owner(Buffer *buffer)
{
    BufferPool *pool = (BufferPool *)((uint8_t *)buffer - buffer->offset);
    if (buffer->guard != BUFFER_MAGIC || buffer->end_guard != BUFFER_END)
        buffer_fault();
    if (pool->guard != POOL_MAGIC || pool->end_guard != POOL_END)
        buffer_fault();
    return pool;
}

void *buffer_alloc(BufferPool *pool, unsigned length)
{
    unsigned size = allocation_size(pool, length);
    FreeBlock *best = NULL;

    /* Prefer the first fit after the last allocation. If the scan wraps,
     * keep the smallest block that could satisfy the request. */
    interrupt_lock();
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        FreeBlock *block = (FreeBlock *)entry;
        if (!in_pool(pool, block))
            __asm__ volatile("trigger");
        if (block->size < size)
            continue;
        if (!best || block->size < best->size)
            best = block;
        if ((uintptr_t)block > pool->last) {
            best = block;
            break;
        }
    }
    void *result = NULL;
    if (best) {
        pool->last = (uintptr_t)best;
        if (best->size > size + sizeof(FreeBlock)) {
            FreeBlock *tail = (FreeBlock *)((uint8_t *)best + size);
            tail->size = best->size - size;
            tail->links = best->links;
            tail->links.next->previous = &tail->links;
            tail->links.previous->next = &tail->links;
        } else {
            size = best->size;
            unlink(&best->links);
        }
        unsigned gap = padding(sizeof(Buffer) + pool->prefix, pool->alignment);
        result = prepare_buffer(pool, (Buffer *)((uint8_t *)best + gap), size);
    }
    interrupt_unlock();
    return result;
}

void buffer_check(void *data)
{
    if (data)
        owner((Buffer *)data - 1);
}

static void return_block(BufferPool *pool, FreeBlock *block)
{
    ListHead *head = &pool->available;
    ListHead *entry = head->next;
    while (entry != head) {
        FreeBlock *free = (FreeBlock *)entry;
        if (!in_pool(pool, free)) {
            __asm__ volatile("trigger");
            return;
        }
        if ((uintptr_t)free > (uintptr_t)block)
            break;
        if ((uintptr_t)free + free->size > (uintptr_t)block) {
            __asm__ volatile("trigger");
            return;
        }
        entry = entry->next;
    }
    list_insert_tail(&block->links, entry);
    if (block->links.previous != head) {
        FreeBlock *previous = (FreeBlock *)block->links.previous;
        if ((uintptr_t)previous + previous->size == (uintptr_t)block) {
            previous->size += block->size;
            unlink(&block->links);
            block = previous;
        }
    }
    if ((uintptr_t)block + block->size == (uintptr_t)entry) {
        block->size += ((FreeBlock *)entry)->size;
        unlink(entry);
    }
}

void buffer_release(void *data)
{
    trace_caller();
    if (!data)
        return;
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = owner(buffer);
    unsigned gap = padding(sizeof(Buffer) + pool->prefix, pool->alignment);
    interrupt_lock();
    if (!--buffer->references) {
        unsigned size = buffer->size;
        buffer->guard = BUFFER_RELEASED;
        unlink(&buffer->links);
        FreeBlock *block = (FreeBlock *)((uint8_t *)buffer - gap);
        block->size = size;
        return_block(pool, block);
    }
    interrupt_unlock();
}

unsigned buffer_size(const void *data)
{
    return ((const Buffer *)data - 1)->size;
}

unsigned buffer_capacity(BufferPool *pool, unsigned length)
{
    interrupt_lock();
    unsigned size = allocation_size(pool, length);
    unsigned count = 0;
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next)
        count += ((FreeBlock *)entry)->size / size;
    interrupt_unlock();
    return count;
}

void buffer_shrink(void *data, int length)
{
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = owner(buffer);
    length += padding(length, pool->alignment);
    if (length > buffer->size)
        buffer_fault();
    int remaining = buffer->size - length;
    unsigned header = overhead(pool);
    if (remaining < (int)sizeof(FreeBlock) || remaining < 2 * (int)header)
        return;
    unsigned old = buffer->size;
    buffer->size = header + length;
    Buffer *tail = (Buffer *)((uint8_t *)buffer + buffer->size);
    buffer_release(prepare_buffer(pool, tail, old - buffer->size));
}

unsigned buffer_largest(BufferPool *pool)
{
    interrupt_lock();
    unsigned largest = 0;
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        unsigned size = ((FreeBlock *)entry)->size;
        if (size > largest)
            largest = size;
    }
    interrupt_unlock();
    unsigned header = overhead(pool);
    return largest < header ? 0 : (largest - header) & -pool->alignment;
}

BufferPool *buffer_init(void *storage, unsigned size)
{
    uint8_t *base = storage;
    BufferPool *pool = (BufferPool *)(base + padding((uintptr_t)base, sizeof(uint32_t)));
    FreeBlock *block = (FreeBlock *)(pool + 1);
    block->size = base + size - (uint8_t *)block;
    pool->alignment = sizeof(uint32_t);
    pool->prefix = 0;
    pool->last = 0;
    pool->guard = POOL_MAGIC;
    pool->end_guard = POOL_END;
    pool->size = size;
    pool->lock = 0;
    clear_link(&pool->queue);
    clear_link(&pool->available);
    list_insert_tail(&block->links, &pool->available);
    return pool;
}

void buffer_push(void *data)
{
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = owner(buffer);
    interrupt_lock();
    buffer->references = 1;
    buffer->channels = CHANNEL;
    if (buffer->links.next == &buffer->links) {
        owner(buffer);
        if ((uintptr_t)buffer->links.next & 3)
            buffer_fault();
        if ((uintptr_t)buffer->links.previous & 3)
            buffer_fault();
        if ((uintptr_t)pool->queue.previous & 3)
            buffer_fault();
        if ((uintptr_t)pool->queue.next & 3)
            buffer_fault();
        list_insert_tail(&buffer->links, &pool->queue);
    }
    owner(buffer);
    interrupt_unlock();
}

void *buffer_pop(BufferPool *pool)
{
    interrupt_lock();
    ListHead *head = &pool->queue;
    for (ListHead *link = head->next; link != head; link = link->next) {
        Buffer *buffer = (Buffer *)((uint8_t *)link - offsetof(Buffer, links));
        if (buffer->channels & CHANNEL) {
            buffer->channels &= ~CHANNEL;
            interrupt_unlock();
            owner(buffer);
            return buffer + 1;
        }
    }
    interrupt_unlock();
    return NULL;
}

/* The release build walks both lists on exhaustion with logging disabled. */
void buffer_inspect(BufferPool *pool)
{
    interrupt_lock();
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
    }
    head = &pool->queue;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
    }
    interrupt_unlock();
}
