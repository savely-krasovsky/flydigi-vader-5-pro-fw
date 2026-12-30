#ifndef SI_BLUETOOTH_BULK_POOL_H
#define SI_BLUETOOTH_BULK_POOL_H

#include "btctrler/btcontroller_modules.h"
#include "btctrler/bulk.h"
#include "kernel/semaphore.h"

typedef struct {
    uint8_t percent;
    int16_t used;
} LinkQuota;

_Static_assert(sizeof(LinkQuota) == 4 && offsetof(LinkQuota, used) == 2, "BR/EDR quota");

/* Each pool ends at a linker symbol immediately after its last word. */
extern uint32_t acl_tx_pool_end[];
extern uint32_t acl_rx_pool_end[];

extern LinkQuota acl_rx_quotas[BR_EDR_LINKS];
extern Semaphore acl_tx_ready;

static inline struct lbuff_head *tx_pool(void)
{
    return (struct lbuff_head *)acl_tx_pool;
}

static inline int rx_bytes(void)
{
    return (acl_rx_pool_end - acl_rx_pool) * (int)sizeof *acl_rx_pool;
}

static inline struct lbuff_head *rx_pool(void)
{
    return (struct lbuff_head *)acl_rx_pool;
}

#endif
