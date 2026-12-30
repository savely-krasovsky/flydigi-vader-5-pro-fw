#include "kernel/buffer.h"
#include "kernel/buffer_geometry.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/trace.h"
#include <stdbool.h>

enum { WORD_BYTES = sizeof(uint32_t) };

/* The guards around the header of a pool and of a packet. */
enum {
    POOL_MAGIC = 0x87654321,
    POOL_END = 0x98765432,
    BUFFER_MAGIC = 0x12345678,
    BUFFER_END = 0x23456789,
    BUFFER_RELEASED = 0x01234567
};

/* A bit for each reader of a queue. This board has one. */
enum { CHANNEL = 1u << 0, CHANNELS = 8 };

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

static bool in_pool(const BufferPool *pool, const FreeBlock *block)
{
    return (uintptr_t)pool < (uintptr_t)block && (uintptr_t)block <= (uintptr_t)pool + pool->size;
}

/* A broken free list stops the debugger. A broken header resets the chip. */
static void free_list_fault(void)
{
    __asm__ volatile("trigger");
}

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

/* Prefer the first fit after the last allocation. If the scan wraps, take the
 * smallest block that is large enough. */
static FreeBlock *find_block(BufferPool *pool, unsigned size)
{
    FreeBlock *smallest = NULL;
    ListHead *head = &pool->free_anchor.links;
    void *cursor = head->next;
    while (cursor != head) {
        FreeBlock *block = cursor;
        if (!in_pool(pool, block))
            free_list_fault();
        if (block->size >= size) {
            if (!smallest || smallest->size > block->size)
                smallest = block;
            if ((uintptr_t)block > pool->last)
                return block;
        }
        cursor = block->links.next;
    }
    return smallest;
}

/* Take size bytes from the block and leave the rest in its place in the list.
 * Returns the size of the whole block if the rest is too small to be one. */
static unsigned split_block(FreeBlock *block, unsigned size)
{
    if (block->size <= size + sizeof(FreeBlock)) {
        size = block->size;
        join_links(&block->links);
        return size;
    }
    FreeBlock *tail = (FreeBlock *)((uint8_t *)block + size);
    tail->size = block->size - size;
    ListHead *previous = block->links.previous, *next = block->links.next;
    next->previous = &tail->links;
    tail->links.next = next;
    tail->links.previous = previous;
    previous->next = &tail->links;
    return size;
}

void *buffer_alloc(BufferPool *pool, unsigned length)
{
    unsigned gap = buffer_gap(pool);
    unsigned size = buffer_allocation_size(pool, length);
    void *result = NULL;
    local_irq_disable();
    FreeBlock *block = find_block(pool, size);
    if (block) {
        pool->last = (uintptr_t)block;
        size = split_block(block, size);
        result = prepare_buffer(pool, (Buffer *)((uint8_t *)block + gap), size);
    }
    local_irq_enable();
    return result;
}

/* Only the reads of the lists are left of a consistency check. */
void buffer_inspect(BufferPool *pool)
{
    local_irq_disable();
    ListHead *head = &pool->free_anchor.links;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
    }
    head = &pool->queue;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
    }
    local_irq_enable();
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
        if (!in_pool(pool, current)) {
            free_list_fault();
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
            free_list_fault();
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
    FreeBlock *block = (FreeBlock *)((uint8_t *)buffer - buffer_gap(pool));
    unsigned size = buffer->entry.size;
    local_irq_disable();
    if (!--buffer->entry.references) {
        buffer->guard = BUFFER_RELEASED;
        join_links(&buffer->entry.links);
        block->size = size;
        return_block(pool, block);
    }
    local_irq_enable();
}

static void clear_link(ListHead *link)
{
    link->next = link;
    link->previous = link;
}

unsigned buffer_size(const void *data)
{
    return ((const Buffer *)data - 1)->entry.size;
}

/* The tail becomes a packet of its own and is released. */
static void release_tail(BufferPool *pool, Buffer *tail, unsigned size)
{
    tail->entry.channels = 0;
    tail->entry.references = 1;
    tail->entry.size = size;
    tail->entry.offset = (uintptr_t)tail - (uintptr_t)pool;
    tail->guard = BUFFER_MAGIC;
    tail->entry.end_guard = BUFFER_END;
    clear_link(&tail->entry.links);
    buffer_release(tail + 1);
}

void buffer_shrink(void *data, int length)
{
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = BUFFER_OWNER(buffer);
    CHECK_HEADERS(pool, &buffer->entry);
    length += (int)buffer_padding(length, pool->alignment);
    if (length > buffer->entry.size)
        buffer_fault();
    int old = buffer->entry.size;
    if (old <= length)
        return;
    int gap = (int)buffer_gap(pool);
    int header = pool->prefix + (int)sizeof(Buffer) + gap;
    /* The rest has to hold a header besides that of this packet. */
    int remaining = old - length;
    if ((unsigned)remaining < sizeof(FreeBlock) || remaining < 2 * header)
        return;
    buffer->entry.size = header + length;
    Buffer *tail = (Buffer *)((uint8_t *)data + pool->prefix + length + gap);
    release_tail(pool, tail, old - buffer->entry.size);
}

unsigned buffer_largest(BufferPool *pool)
{
    local_irq_disable();
    unsigned largest = 0;
    ListHead *head = &pool->free_anchor.links;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        unsigned size = ((FreeBlock *)entry)->size;
        if (largest < size)
            largest = size;
    }
    local_irq_enable();
    int header = (int)(sizeof(Buffer) + buffer_gap(pool) + pool->prefix);
    return (int)largest < header ? 0 : (largest - header) & -pool->alignment;
}

BufferPool *buffer_init(void *storage, unsigned size)
{
    uintptr_t start = (uintptr_t)storage;
    BufferPool *pool = (BufferPool *)(start + buffer_padding(start, WORD_BYTES));
    uintptr_t first = (uintptr_t)(pool + 1);
    FreeBlock *block = (FreeBlock *)(first + buffer_padding(first, WORD_BYTES));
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

static void check_aligned(const ListHead *link)
{
    if ((uintptr_t)link & (WORD_BYTES - 1))
        buffer_fault();
}

void buffer_push(void *data)
{
    Buffer *buffer = (Buffer *)data - 1;
    BufferPool *pool = BUFFER_OWNER(buffer);
    CHECK_HEADERS(pool, &buffer->entry);
    local_irq_disable();
    BufferEntry *entry = (BufferEntry *)data - 1;
    /* One reference per destination. Only channel zero is active here. */
    entry->references = 0;
    for (unsigned bit = 0; bit < CHANNELS; ++bit)
        if (CHANNEL & (1u << bit))
            ++entry->references;
    entry->channels = CHANNEL;
    if (entry->links.next == &entry->links) {
        CHECK_HEADERS(pool, entry);
        check_aligned(entry->links.next);
        check_aligned(entry->links.previous);
        check_aligned(pool->queue.previous);
        check_aligned(pool->queue.next);
        list_insert_tail(&entry->links, &pool->queue);
    }
    CHECK_HEADERS(pool, entry);
    local_irq_enable();
}

void *buffer_pop(BufferPool *pool)
{
    local_irq_disable();
    ListHead *head = &pool->queue;
    for (ListHead *link = head->next; link != head; link = link->next) {
        BufferEntry *entry = (BufferEntry *)link;
        if (entry->channels & CHANNEL) {
            entry->channels &= ~CHANNEL;
            local_irq_enable();
            CHECK_HEADERS(pool, entry);
            return entry + 1;
        }
    }
    local_irq_enable();
    return NULL;
}
