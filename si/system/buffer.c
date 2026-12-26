#include "system/buffer.h"
#include "system/buffer_guard.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include <stdbool.h>

enum { WORD_BYTES = sizeof(uint32_t), BUFFER_RELEASED = 0x01234567, CHANNEL = 1 };

static unsigned padding(unsigned value, unsigned alignment)
{
    unsigned remainder = value & (alignment - 1);
    return remainder ? alignment - remainder : 0;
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
    buffer->entry.size = size;
    buffer->entry.offset = (uintptr_t)buffer - (uintptr_t)pool;
    buffer->entry.channels = 0;
    buffer->entry.references = 1;
    buffer->guard = BUFFER_MAGIC;
    buffer->entry.end_guard = BUFFER_END;
    clear_link(&buffer->entry.links);
    return buffer + 1;
}

void *buffer_alloc(BufferPool *pool, unsigned length)
{
    unsigned header = sizeof(Buffer) + pool->prefix;
    unsigned alignment = pool->alignment;
    unsigned gap = padding(header, alignment);
    unsigned size = header + gap + length;
    size += padding(size, alignment);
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
        result = prepare_buffer(pool, (Buffer *)((uint8_t *)best + gap), size);
    }
    interrupt_unlock();
    return result;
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
    BufferPool *pool = BUFFER_OWNER(buffer);
    CHECK_HEADERS(pool, &buffer->entry);
    unsigned size = buffer->entry.size;
    unsigned gap = padding(sizeof(Buffer) + pool->prefix, pool->alignment);
    interrupt_lock();
    if (!--buffer->entry.references) {
        buffer->guard = BUFFER_RELEASED;
        unlink(&buffer->entry.links);
        FreeBlock *block = (FreeBlock *)((uint8_t *)buffer - gap);
        block->size = size;
        return_block(pool, block);
    }
    interrupt_unlock();
}

BUFFER_QUERY_CODE unsigned buffer_size(const void *data)
{
    return ((const Buffer *)data - 1)->entry.size;
}

void buffer_shrink(void *data, int length)
{
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = BUFFER_OWNER(buffer);
    CHECK_HEADERS(pool, &buffer->entry);
    int misalignment = length & (pool->alignment - 1);
    if (misalignment)
        length += pool->alignment - misalignment;
    if (length > buffer->entry.size)
        buffer_fault();
    int old = buffer->entry.size;
    if (old <= length)
        return;
    int prefix = pool->prefix;
    int alignment = pool->alignment;
    int header = prefix + sizeof(Buffer);
    int remainder = header & (alignment - 1);
    int gap = remainder ? alignment - remainder : 0;
    header += gap;
    /* Splitting must leave a complete second header behind the payload. */
    int remaining = old - length;
    if ((unsigned)remaining < sizeof(FreeBlock) || remaining < 2 * header)
        return;
    buffer->entry.size = header + length;
    Buffer *tail = (Buffer *)((uint8_t *)data + pool->prefix + length + gap);
    tail->entry.channels = 0;
    tail->entry.references = 1;
    tail->entry.size = old - buffer->entry.size;
    tail->entry.offset = (uintptr_t)tail - (uintptr_t)pool;
    tail->guard = BUFFER_MAGIC;
    tail->entry.end_guard = BUFFER_END;
    clear_link(&tail->entry.links);
    buffer_release(tail + 1);
}

unsigned buffer_largest(BufferPool *pool)
{
    interrupt_lock();
    unsigned largest = 0;
    ListHead *head = &pool->available;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        unsigned size = ((FreeBlock *)entry)->size;
        if (largest < size)
            largest = size;
    }
    interrupt_unlock();
    int prefix = pool->prefix;
    int alignment = pool->alignment;
    int header = prefix + sizeof(Buffer);
    int remainder = header & (alignment - 1);
    int gap = remainder ? alignment - remainder : 0;
    int size = (int)sizeof(Buffer) + gap + prefix;
    return (int)largest < size ? 0 : (largest - size) & -alignment;
}

BufferPool *buffer_init(void *storage, unsigned size)
{
    uintptr_t start = (uintptr_t)storage;
    uintptr_t skew = start & (WORD_BYTES - 1);
    BufferPool *pool = (BufferPool *)(start + (skew ? WORD_BYTES - skew : 0));
    /* The first free block has its own alignment, even though this board
     * requests the same word alignment as the pool header. */
    uintptr_t first = (uintptr_t)(pool + 1);
    skew = first & (WORD_BYTES - 1);
    FreeBlock *block = (FreeBlock *)(first + (skew == 0 ? 0 : WORD_BYTES - skew));
    block->size = start + size - (uintptr_t)block;
    pool->alignment = WORD_BYTES;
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
    BufferPool *pool = BUFFER_OWNER(buffer);
    CHECK_HEADERS(pool, &buffer->entry);
    interrupt_lock();
    BufferEntry *entry = (BufferEntry *)data - 1;
    /* One reference per destination. Only channel zero is active here. */
    entry->references = 0;
    for (unsigned bit = 0; bit < 8; ++bit)
        if (CHANNEL & (1u << bit))
            ++entry->references;
    entry->channels = CHANNEL;
    if (entry->links.next == &entry->links) {
        CHECK_HEADERS(pool, entry);
        if ((uintptr_t)entry->links.next & 3)
            buffer_fault();
        if ((uintptr_t)entry->links.previous & 3)
            buffer_fault();
        if ((uintptr_t)pool->queue.previous & 3)
            buffer_fault();
        if ((uintptr_t)pool->queue.next & 3)
            buffer_fault();
        list_insert_tail(&entry->links, &pool->queue);
    }
    CHECK_HEADERS(pool, entry);
    interrupt_unlock();
}

void *buffer_pop(BufferPool *pool)
{
    interrupt_lock();
    ListHead *head = &pool->queue;
    for (ListHead *link = head->next; link != head; link = link->next) {
        BufferEntry *entry = (BufferEntry *)link;
        if (entry->channels & CHANNEL) {
            entry->channels &= ~CHANNEL;
            interrupt_unlock();
            CHECK_HEADERS(pool, entry);
            return entry + 1;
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
