#ifndef SI_BLUETOOTH_PACKET_POOL_H
#define SI_BLUETOOTH_PACKET_POOL_H

#include <stdbool.h>
#include "base/list.h"

/* The HCI and LE pools leave claimed packets on the queue until release. */
typedef struct {
    ListHead queued, available;
} PacketPool;

_Static_assert(sizeof(PacketPool) == 16, "Controller packet pool");

PacketPool *packet_pool_init(void *memory, unsigned size);
void *packet_alloc(PacketPool *pool, unsigned size);
void packet_release(void *data);
void *packet_trim(void *data, unsigned size);
void packet_push(void *data);
void *packet_pop(PacketPool *pool);
bool packet_pool_empty(PacketPool *pool);
void packet_pool_clear(PacketPool *pool);

#endif
