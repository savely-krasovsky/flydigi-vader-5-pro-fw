#include "bluetooth/le_queue.h"
#include "bluetooth/packet_pool.h"
#include "reconstruction/ram.h"
#include "system/assert.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include <stddef.h>
#include <stdint.h>

enum { LIVE = 0x5a5a5a5a, RELEASED = 0xa5a5a5a5 };

typedef struct {
    uint32_t guard;
    ListHead entry;
    uint16_t length;
    uint32_t end_guard;
} FreePacket;

typedef struct {
    uint32_t guard;
    ListHead entry;
    PacketPool *pool;
    uint16_t length;
    uint8_t claimed, references;
    uint32_t end_guard;
} Packet;

_Static_assert(sizeof(FreePacket) == 20 && offsetof(FreePacket, entry) == 4 &&
                   offsetof(FreePacket, length) == 12 && offsetof(FreePacket, end_guard) == 16,
               "Free controller packet");
_Static_assert(sizeof(Packet) == 24 && offsetof(Packet, entry) == 4 &&
                   offsetof(Packet, pool) == 12 && offsetof(Packet, length) == 16 &&
                   offsetof(Packet, references) == 19 && offsetof(Packet, end_guard) == 20,
               "Controller packet");

#define QUEUED_PACKET(link) ((Packet *)((uint8_t *)(link) - offsetof(Packet, entry)))
#define FREE_PACKET(link)   ((FreePacket *)((uint8_t *)(link) - offsetof(FreePacket, entry)))

/* The controller allocator and both DMA wrappers share short branches
 * to the same intrusive list operations. Detaching a block leaves its
 * successor intact for the coalescing walk. */
#pragma code_seg(".text.le.pool")
static void packet_detach(ListHead *entry)
{
    ListHead *previous = entry->previous, *next = entry->next;
    next->previous = previous;
    previous->next = next;
}

void *packet_alloc(PacketPool *pool, unsigned size)
{
    void *data = NULL;
    size += sizeof(Packet);
    unsigned remainder = size & (sizeof(uint32_t) - 1);
    if (remainder)
        size += sizeof(uint32_t) - remainder;
    critical_enter();
    for (ListHead *entry = pool->available.next; entry != &pool->available; entry = entry->next) {
        uintptr_t address = (uintptr_t)entry - offsetof(FreePacket, entry);
        FreePacket *block = (FreePacket *)address;
        if (block->length < size)
            continue;

        /* A remainder equal to one free header stays in this packet. */
        if (block->length > size + sizeof *block) {
            FreePacket *tail = (FreePacket *)(address + size);
            tail->length = block->length - size;
            ListHead *previous = entry->previous, *next = entry->next;
            next->previous = &tail->entry;
            tail->entry.next = next;
            tail->entry.previous = previous;
            previous->next = &tail->entry;
            tail->guard = LIVE;
            tail->end_guard = LIVE;
        } else {
            size = block->length;
            packet_detach(entry);
        }
        Packet *packet = QUEUED_PACKET(entry);
        packet->pool = pool;
        packet->claimed = 0;
        packet->length = size;
        packet->references = 0;
        packet->guard = LIVE;
        packet->end_guard = LIVE;
        entry->next = entry;
        entry->previous = entry;
        data = packet + 1;
        break;
    }
    interrupt_unlock();
    return data;
}

void *le_dma_alloc(bool transmit, unsigned size)
{
    PacketPool *pool;
    if (!transmit) {
        BR23_ASSERT(controller.le_rx);
        pool = controller.le_rx;
    } else {
        BR23_ASSERT(controller.le_tx);
        pool = controller.le_tx;
    }
    return packet_alloc(pool, size);
}

static void packet_append(ListHead *entry, ListHead *head)
{
    ListHead *previous = head->previous;
    head->previous = entry;
    *entry = (ListHead){head, previous};
    previous->next = entry;
}

static void coalesce(ListHead *head)
{
    uintptr_t previous = 0;
    ListHead *entry = head->next;
    while (entry != head) {
        uintptr_t address = (uintptr_t)entry - offsetof(FreePacket, entry);
        FreePacket *tail = (FreePacket *)previous;
        if (tail && previous + tail->length == address) {
            tail->length += FREE_PACKET(entry)->length;
            packet_detach(entry);
        } else {
            previous = address;
        }
        entry = FREE_PACKET(entry)->entry.next;
    }
}

void packet_release(void *data)
{
    if (!data)
        return;
    critical_enter();
    Packet *packet = (Packet *)data - 1;
    BR23_ASSERT(packet->guard == LIVE && packet->end_guard == LIVE);
    packet->guard = RELEASED;
    packet->end_guard = RELEASED;
    ListHead *available = &packet->pool->available;
    packet_detach(&packet->entry);
    FreePacket *block = (FreePacket *)packet;
    block->length = packet->length;

    ListHead *next = available->next;
    while (next != available) {
        FreePacket *other = FREE_PACKET(next);
        if ((uintptr_t)other > (uintptr_t)block)
            break;
        if ((uintptr_t)other + other->length > (uintptr_t)block) {
            interrupt_unlock();
            return;
        }
        next = next->next;
    }
    /* Only the highest-address block goes on the tail. Otherwise splice
     * the freed block before its successor in address order. */
    if (next == available) {
        packet_append(&block->entry, available);
    } else {
        ListHead *previous = next->previous;
        next->previous = &block->entry;
        block->entry = (ListHead){next, previous};
        previous->next = &block->entry;
    }
    coalesce(available);
    interrupt_unlock();
}

void le_dma_release(void *data)
{
    packet_release(data);
}

#pragma code_seg()

PacketPool *packet_pool_init(void *memory, unsigned size)
{
    /* The two list heads and both guard words need word alignment. */
    if ((uintptr_t)memory & 3) {
        unsigned offset = 4 - ((uintptr_t)memory & 3);
        size -= offset;
        memory = (uint8_t *)memory + offset;
    }
    if ((uintptr_t)memory & 3) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    PacketPool *pool = memory;
    FreePacket *first = (FreePacket *)(pool + 1);
    first->length = size - sizeof *pool - sizeof *first;
    first->guard = LIVE;
    first->end_guard = LIVE;
    pool->queued.next = &pool->queued;
    pool->queued.previous = &pool->queued;
    pool->available.next = &pool->available;
    pool->available.previous = &pool->available;
    packet_append(&first->entry, &pool->available);
    return pool;
}

void packet_push(void *data)
{
    Packet *packet = (Packet *)data - 1;
    critical_enter();
    packet->claimed = 0;
    if (!packet->references++)
        packet_append(&packet->entry, &packet->pool->queued);
    interrupt_unlock();
}

void *packet_pop(PacketPool *pool)
{
    critical_enter();
    for (ListHead *entry = pool->queued.next; entry != &pool->queued; entry = entry->next) {
        Packet *packet = QUEUED_PACKET(entry);
        if (!packet->claimed) {
            packet->claimed = 1;
            interrupt_unlock();
            return (uint8_t *)entry + (sizeof *packet - offsetof(Packet, entry));
        }
    }
    interrupt_unlock();
    return NULL;
}

bool packet_pool_empty(PacketPool *pool)
{
    critical_enter();
    bool empty = pool->queued.next == &pool->queued;
    interrupt_unlock();
    return empty;
}

void packet_pool_clear(PacketPool *pool)
{
    critical_enter();
    ListHead *entry = pool->queued.next;
    while (entry != &pool->queued) {
        ListHead *next = entry->next;
        packet_release(QUEUED_PACKET(entry) + 1);
        entry = next;
    }
    interrupt_unlock();
}

/* The receive path trims a DMA packet in place. Keep this RX-only
 * operation with the RF section that consumes it. */
#pragma code_seg(".text.le.radio")
void *packet_trim(void *data, unsigned size)
{
    Packet *packet = (Packet *)data - 1;
    unsigned remainder = size & (sizeof(uint32_t) - 1);
    if (remainder)
        size += sizeof(uint32_t) - remainder;
    if (size >= packet->length) {
        cpu_assert_debug();
        for (;;) {
        }
    }

    if (size > packet->length - sizeof *packet)
        return NULL;

    /* A split needs space for a second header and its free block.
     * Return the unused tail through the ordinary coalescing path. */
    critical_enter();
    if (size + 2 * sizeof *packet < packet->length) {
        Packet *tail = (Packet *)((uint8_t *)data + size);
        tail->pool = packet->pool;
        tail->length = packet->length - size - sizeof *packet;
        tail->references = 0;
        tail->entry.previous = tail->entry.next = &tail->entry;
        packet->length = size + sizeof *packet;
        tail->guard = LIVE;
        tail->end_guard = LIVE;
        packet_release(tail + 1);
    }
    interrupt_unlock();
    return data;
}
