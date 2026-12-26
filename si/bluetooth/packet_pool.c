#include "bluetooth/packet_pool.h"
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

_Static_assert(sizeof(FreePacket) == 20 && offsetof(FreePacket, length) == 12,
               "Free controller packet");
_Static_assert(sizeof(Packet) == 24 && offsetof(Packet, pool) == 12 &&
                   offsetof(Packet, length) == 16 && offsetof(Packet, references) == 19,
               "Controller packet");

static Packet *queued_packet(ListHead *entry)
{
    return (Packet *)((uint8_t *)entry - offsetof(Packet, entry));
}

static FreePacket *free_packet(ListHead *entry)
{
    return (FreePacket *)((uint8_t *)entry - offsetof(FreePacket, entry));
}

static void unlink_packet(ListHead *entry)
{
    entry->next->previous = entry->previous;
    entry->previous->next = entry->next;
}

static unsigned padding(uintptr_t address)
{
    unsigned remainder = address & 3;
    return remainder ? 4 - remainder : 0;
}

PacketPool *packet_pool_init(void *memory, unsigned size)
{
    unsigned offset = padding((uintptr_t)memory);
    PacketPool *pool = (PacketPool *)((uint8_t *)memory + offset);
    size -= offset;
    FreePacket *first = (FreePacket *)(pool + 1);
    first->length = size - sizeof *pool - sizeof *first;
    first->guard = LIVE;
    first->end_guard = LIVE;
    pool->queued.next = pool->queued.previous = &pool->queued;
    pool->available.next = pool->available.previous = &pool->available;
    list_insert_tail(&first->entry, &pool->available);
    return pool;
}

void *packet_alloc(PacketPool *pool, unsigned size)
{
    size += sizeof(Packet);
    size += padding(size);
    critical_enter();
    for (ListHead *entry = pool->available.next; entry != &pool->available; entry = entry->next) {
        FreePacket *block = free_packet(entry);
        if (block->length < size)
            continue;

        if (block->length > size + sizeof *block) {
            FreePacket *tail = (FreePacket *)((uint8_t *)block + size);
            tail->length = block->length - size;
            tail->entry.next = entry->next;
            tail->entry.previous = entry->previous;
            entry->next->previous = &tail->entry;
            entry->previous->next = &tail->entry;
            tail->guard = tail->end_guard = LIVE;
        } else {
            unlink_packet(entry);
            size = block->length;
        }
        Packet *packet = (Packet *)block;
        packet->pool = pool;
        packet->length = size;
        packet->claimed = packet->references = 0;
        packet->guard = packet->end_guard = LIVE;
        packet->entry.next = packet->entry.previous = &packet->entry;
        interrupt_unlock();
        return packet + 1;
    }
    interrupt_unlock();
    return NULL;
}

static void coalesce(ListHead *head)
{
    FreePacket *previous = NULL;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        FreePacket *block = free_packet(entry);
        if (previous && (uint8_t *)previous + previous->length == (uint8_t *)block) {
            previous->length += block->length;
            unlink_packet(entry);
        } else {
            previous = block;
        }
    }
}

void packet_release(void *data)
{
    if (!data)
        return;
    critical_enter();
    Packet *packet = (Packet *)data - 1;
    if (packet->guard != LIVE || packet->end_guard != LIVE) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    packet->guard = packet->end_guard = RELEASED;
    ListHead *available = &packet->pool->available;
    unlink_packet(&packet->entry);
    FreePacket *block = (FreePacket *)packet;
    block->length = packet->length;

    ListHead *next = available->next;
    while (next != available) {
        FreePacket *other = free_packet(next);
        if ((uintptr_t)other > (uintptr_t)block)
            break;
        if ((uintptr_t)other + other->length > (uintptr_t)block) {
            interrupt_unlock();
            return;
        }
        next = next->next;
    }
    list_insert_tail(&block->entry, next);
    coalesce(available);
    interrupt_unlock();
}

void packet_push(void *data)
{
    Packet *packet = (Packet *)data - 1;
    critical_enter();
    packet->claimed = 0;
    if (!packet->references++)
        list_insert_tail(&packet->entry, &packet->pool->queued);
    interrupt_unlock();
}

void *packet_pop(PacketPool *pool)
{
    critical_enter();
    for (ListHead *entry = pool->queued.next; entry != &pool->queued; entry = entry->next) {
        Packet *packet = queued_packet(entry);
        if (!packet->claimed) {
            packet->claimed = 1;
            interrupt_unlock();
            return packet + 1;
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
        packet_release(queued_packet(entry) + 1);
        entry = next;
    }
    interrupt_unlock();
}

void packet_trim(void *data, unsigned size)
{
    Packet *packet = (Packet *)data - 1;
    size += padding(size);
    if (size + sizeof *packet > packet->length) {
        cpu_assert_debug();
        for (;;) {
        }
    }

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
        tail->guard = tail->end_guard = LIVE;
        packet_release(tail + 1);
    }
    interrupt_unlock();
}
