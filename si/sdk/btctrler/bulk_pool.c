#include "btctrler/bulk_pool.h"
#include "system/generic/lbuf.h"
#include <string.h>

LinkQuota acl_rx_quotas[BR_EDR_LINKS];
Semaphore acl_tx_ready;

_Static_assert(sizeof acl_rx_quotas == 8 && sizeof acl_tx_ready == 80, "ACL flow control");
_Static_assert(BT_ACL_MIN_POOL_SIZE ==
                   sizeof(struct lbuff_head) + sizeof(struct list_head) + sizeof(uint32_t),
               "ACL pool and initial free block");

static int tx_bytes(void)
{
    return (acl_tx_pool_end - acl_tx_pool) * (int)sizeof *acl_tx_pool;
}

void bulk_start(void)
{
    semaphore_create(&acl_tx_ready, 0);
    memset(acl_rx_quotas, 0, sizeof acl_rx_quotas);
    lbuf_init(acl_tx_pool, tx_bytes(), sizeof(uint32_t), 0);
    lbuf_init(acl_rx_pool, rx_bytes(), sizeof(uint32_t), 0);
}

void *bt_malloc(unsigned size)
{
    void *data = lbuf_alloc(tx_pool(), size);
    if (data)
        memset(data, 0, size);
    else
        lbuf_dump(tx_pool());
    return data;
}

void bt_free(void *data)
{
    lbuf_free_check(data, (uintptr_t)__builtin_return_address(0));
    lbuf_free(data);
}
