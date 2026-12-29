#include "sdk/btctrler/bulk_pool.h"
#include "kernel/trace.h"
#include <string.h>

/* SI reserves 3 KiB for outgoing ACL packets and 12 KiB for incoming packets. */
#define CONFIG_BT_TX_BUFF_SIZE (3 * 1024)
#define CONFIG_BT_RX_BUFF_SIZE (12 * 1024)

uint32_t acl_tx_pool[CONFIG_BT_TX_BUFF_SIZE / sizeof(uint32_t)]
    __attribute__((section(".bredr_tx_bulk")));
uint32_t acl_rx_pool[CONFIG_BT_RX_BUFF_SIZE / sizeof(uint32_t)]
    __attribute__((section(".bredr_rx_bulk")));

LinkQuota acl_rx_quotas[BR_EDR_LINKS];
Semaphore acl_tx_ready;

_Static_assert(sizeof acl_rx_quotas == 8 && sizeof acl_tx_ready == 80, "ACL flow control");

static int tx_bytes(void)
{
    return (acl_tx_pool_end - acl_tx_pool) * (int)sizeof *acl_tx_pool;
}

void bulk_start(void)
{
    semaphore_create(&acl_tx_ready, 0);
    memset(acl_rx_quotas, 0, sizeof acl_rx_quotas);
    buffer_init(acl_tx_pool, tx_bytes());
    buffer_init(acl_rx_pool, rx_bytes());
}

void *bt_malloc(unsigned size)
{
    void *data = buffer_alloc(tx_pool(), size);
    if (data)
        memset(data, 0, size);
    else
        buffer_inspect(tx_pool());
    return data;
}

void bt_free(void *data)
{
    trace_caller();
    buffer_check(data);
    buffer_release(data);
}
