#ifndef SI_BLUETOOTH_PACKET_POOL_H
#define SI_BLUETOOTH_PACKET_POOL_H

#include "base/list.h"
#include <stdbool.h>

/* The HCI and LE pools leave claimed packets on the queue until release. */
typedef struct {
    ListHead queued, available;
} PacketPool;

_Static_assert(sizeof(PacketPool) == 16, "Controller packet pool");

/* The size of a pool, before packet_alloc rounds each block up to a word.
 * An empty pool holds one free block after the two list heads. */
enum { PACKET_HEADER_SIZE = 24, PACKET_POOL_OVERHEAD = sizeof(PacketPool) + 20 };
#define PACKET_POOL_BYTES(count, size)                                                             \
    (PACKET_POOL_OVERHEAD + (count) * (PACKET_HEADER_SIZE + (size)))

PacketPool *packet_pool_init(void *memory, unsigned size);
void *packet_alloc(PacketPool *pool, unsigned size);
void packet_release(void *data);
void *packet_trim(void *data, unsigned size);
void packet_push(void *data);
void *packet_pop(PacketPool *pool);
bool packet_pool_empty(PacketPool *pool);
void packet_pool_clear(PacketPool *pool);

typedef struct {
    PacketPool *rx;
    PacketPool *tx;
} LePools;

extern LePools le_pools;
void *le_dma_alloc(bool transmit, unsigned size);
void le_dma_release(void *data);

#endif
