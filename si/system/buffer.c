/* BR23 system.a groups the list and diagnostic helpers with the pool
 * operations in .system.lbuf.text, allowing local calls between them. */
#pragma code_seg(".text.system.lbuf")
#include "system/buffer.h"
#include "system/trace.h"
#pragma code_seg()

#include "driver/p33.h"
#include "system/buffer_guard.h"
#include "system/interrupt.h"

enum { WORD_BYTES = sizeof(uint32_t), BUFFER_RELEASED = 0x01234567, CHANNEL = 1 };

#pragma code_seg(".text.system.lbuf")
/* The library uses the PI32v2 trigger instruction on a corrupt list.
 * Keep this separate from a bad header, which requests a P33 reset. */
#define IN_POOL(pool, block)                                                                       \
    ((uintptr_t)(pool) < (uintptr_t)(block) &&                                                     \
     (uintptr_t)(block) <= (uintptr_t)(pool) + (pool)->size)

/* Removing an entry from either queue leaves its old links intact.
 * They become part of the free block or the next packet. */
static void join_links(ListHead *entry)
{
    list_connect(entry->next, entry->previous);
}

static void *prepare_buffer(BufferPool *pool, Buffer *buffer, unsigned size)
{
    buffer->entry.size = size;
    buffer->entry.offset = (uintptr_t)buffer - (uintptr_t)pool;
    buffer->entry.channels = 0;
    buffer->entry.references = 1;
    buffer->guard = BUFFER_MAGIC;
    buffer->entry.end_guard = BUFFER_END;
    ListHead *links = &buffer->entry.links;
    *links = (ListHead){links, links};
    return buffer + 1;
}

void *buffer_alloc(BufferPool *pool, unsigned length)
{
    unsigned header = sizeof(Buffer) + pool->prefix;
    unsigned alignment = pool->alignment;
    unsigned remainder = header & (alignment - 1);
    unsigned gap = remainder ? alignment - remainder : 0;
    unsigned size = header + gap + length;
    remainder = size & (alignment - 1);
    if (remainder)
        size += alignment - remainder;
    FreeBlock *smallest = NULL;
    FreeBlock *selected = NULL;

    /* Prefer the first fit after the last allocation. If the scan wraps,
     * keep the smallest block that could satisfy the request. */
    interrupt_lock();
    ListHead *head = &pool->free_anchor.links;
    void *cursor = head->next;
    while (cursor != head) {
        FreeBlock *block = cursor;
        if (!IN_POOL(pool, block))
            __asm__ volatile("trigger");
        if (block->size >= size) {
            if (!smallest || smallest->size > block->size)
                smallest = block;
            if ((uintptr_t)block > pool->last) {
                selected = block;
                break;
            }
        }
        cursor = block->links.next;
    }

    FreeBlock *best = selected ? selected : smallest;
    void *result = NULL;
    if (best) {
        pool->last = (uintptr_t)best;
        if (best->size > size + sizeof(FreeBlock)) {
            FreeBlock *tail = (FreeBlock *)((uint8_t *)best + size);
            tail->size = best->size - size;
            ListHead *previous = best->links.previous, *next = best->links.next;
            next->previous = &tail->links;
            tail->links.next = next;
            tail->links.previous = previous;
            previous->next = &tail->links;
        } else {
            size = best->size;
            join_links(&best->links);
        }
        result = prepare_buffer(pool, (Buffer *)((uint8_t *)best + gap), size);
    }
    interrupt_unlock();
    return result;
}

void buffer_inspect(BufferPool *pool)
{
    interrupt_lock();
    ListHead *head = &pool->free_anchor.links;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
    }
    head = &pool->queue;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
    }
    interrupt_unlock();
}

/* The pool has its own reset hook for header and alignment faults. */
void buffer_fault(void)
{
    p33_reset();
}

void buffer_check(void *data)
{
    if (data) {
        Buffer *buffer = (Buffer *)data - 1;
        BufferPool *pool = BUFFER_OWNER(buffer);
        CHECK_HEADERS(pool, &buffer->entry);
    }
}

/* The first block has the pool sentinel as its predecessor. Its
 * zero size prevents a merge across the pool header. */
static void coalesce(FreeBlock *block)
{
    FreeBlock *previous = (FreeBlock *)block->links.previous;
    FreeBlock *next = (FreeBlock *)block->links.next;
    if ((uintptr_t)previous + previous->size == (uintptr_t)block) {
        previous->size += block->size;
        join_links(&block->links);
        block = previous;
    }
    if ((uintptr_t)block + block->size == (uintptr_t)next) {
        block->size += next->size;
        join_links(&next->links);
    }
}

static void return_block(BufferPool *pool, FreeBlock *block)
{
    ListHead *head = &pool->free_anchor.links;
    void *cursor = head->next;
    while (cursor != head) {
        FreeBlock *current = cursor;
        if (!IN_POOL(pool, current)) {
            __asm__ volatile("trigger");
            return;
        }
        if ((uintptr_t)current > (uintptr_t)block) {
            ListHead *entry = &current->links;
            ListHead *previous = entry->previous;
            entry->previous = &block->links;
            block->links.next = entry;
            block->links.previous = previous;
            previous->next = &block->links;
            break;
        }
        if ((uintptr_t)current + current->size > (uintptr_t)block) {
            __asm__ volatile("trigger");
            return;
        }
        cursor = current->links.next;
    }
    if (cursor == head)
        list_insert_tail(&block->links, head);
    coalesce(block);
}

void buffer_release(void *data)
{
    trace_caller();
    if (!data)
        return;
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = BUFFER_OWNER(buffer);
    CHECK_HEADERS(pool, &buffer->entry);
    unsigned header = sizeof(Buffer) + pool->prefix;
    unsigned alignment = pool->alignment;
    unsigned remainder = header & (alignment - 1);
    unsigned gap = remainder ? alignment - remainder : 0;
    FreeBlock *block = (FreeBlock *)((uint8_t *)buffer - gap);
    unsigned size = buffer->entry.size;
    interrupt_lock();
    if (!--buffer->entry.references) {
        buffer->guard = BUFFER_RELEASED;
        join_links(&buffer->entry.links);
        block->size = size;
        return_block(pool, block);
    }
    interrupt_unlock();
}

#pragma code_seg()

static void clear_link(ListHead *link)
{
    link->next = link;
    link->previous = link;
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
    ListHead *head = &pool->free_anchor.links;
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
    clear_link(&pool->free_anchor.links);
    list_insert_tail(&block->links, &pool->free_anchor.links);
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
