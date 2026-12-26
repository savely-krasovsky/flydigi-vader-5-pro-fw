#include "bluetooth/bulk.h"
#include <string.h>
#include "system/buffer.h"
#include "system/buffer_geometry.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include "system/semaphore.h"

typedef struct {
    uint8_t percent;
    int16_t used;
} LinkQuota;

_Static_assert(sizeof(LinkQuota) == 4 && offsetof(LinkQuota, used) == 2, "BR/EDR quota");

/* The linker supplies the bounds of both word-addressed ACL pools. */
extern uint32_t acl_tx_pool[], acl_tx_pool_end[];
extern uint32_t acl_rx_pool[], acl_rx_pool_end[];

typedef struct {
    LinkQuota quotas[BR_EDR_LINKS];
    Semaphore tx_ready;
} BulkControl;

_Static_assert(sizeof(BulkControl) == 88 && offsetof(BulkControl, tx_ready) == 8, "flow control");
static BulkControl bulk;

static int tx_bytes(void)
{
    return (acl_tx_pool_end - acl_tx_pool) * (int)sizeof *acl_tx_pool;
}

static BufferPool *tx_pool(void)
{
    return (BufferPool *)acl_tx_pool;
}

static int rx_bytes(void)
{
    return (acl_rx_pool_end - acl_rx_pool) * (int)sizeof *acl_rx_pool;
}

static BufferPool *rx_pool(void)
{
    return (BufferPool *)acl_rx_pool;
}

void bulk_start(void)
{
    semaphore_create(&bulk.tx_ready, 0);
    memset(bulk.quotas, 0, sizeof bulk.quotas);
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

void lmp_dump(void)
{
    buffer_inspect(rx_pool());
}

void *lmp_malloc(unsigned size)
{
    void *data = buffer_alloc(rx_pool(), size);
    if (data)
        memset(data, 0, size);
    else
        lmp_dump();
    return data;
}

void lmp_free(void *data)
{
    trace_caller();
    buffer_check(data);
    buffer_release(data);
}

TransmitPacket *transmit_front(ListHead *queue)
{
    if (queue->next == queue)
        return NULL;
    return (TransmitPacket *)((uint8_t *)queue->next - offsetof(TransmitPacket, queue));
}

TransmitPacket *transmit_alloc(unsigned size)
{
    TransmitPacket *packet;
    while (!(packet = buffer_alloc(tx_pool(), sizeof *packet + size)))
        semaphore_wait(&bulk.tx_ready, 0);
    packet->offset = 0;
    packet->encryption_before = 0;
    packet->encryption_after = 0;
    packet->event_before = 0;
    packet->event_after = 0;
    uint8_t actions = packet->actions;
    packet->max_slots_after = 0;
    packet->actions = actions & 0xe0;
    packet->queue.next = &packet->queue;
    packet->queue.previous = &packet->queue;
    return packet;
}

void transmit_shrink(TransmitPacket *packet, unsigned length)
{
    buffer_shrink(packet, length + sizeof *packet);
}

void transmit_release(TransmitPacket *packet)
{
    trace_caller();
    buffer_check(packet);
    interrupt_lock();
    list_unlink(&packet->queue);
    interrupt_unlock();
    buffer_release(packet);
    semaphore_post(&bulk.tx_ready);
}

void receive_limit(int link, uint8_t percent)
{
    if (link >= BR_EDR_LINKS) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    bulk.quotas[link].percent = percent;
}

ReceivePacket *receive_alloc(unsigned link, unsigned size)
{
    LinkQuota *quota = &bulk.quotas[link];
    if (quota->percent && quota->used >= rx_bytes() * quota->percent / 100)
        return NULL;
    ReceivePacket *packet = buffer_alloc(rx_pool(), size + sizeof *packet);
    if (packet) {
        memset(packet, 0, sizeof *packet);
        packet->link = link;
        quota->used += buffer_size(packet);
    }
    return packet;
}

void receive_release(ReceivePacket *packet)
{
    LinkQuota *quota = &bulk.quotas[packet->link];
    trace_caller();
    buffer_check(packet);
    quota->used -= buffer_size(packet);
    if (quota->used <= 0)
        quota->used = 0;
    buffer_release(packet);
}

void receive_enqueue(ListHead *queue, ReceivePacket *packet)
{
    interrupt_lock();
    list_insert_tail(&packet->queue, queue);
    interrupt_unlock();
}

unsigned receive_capacity(unsigned size)
{
    return buffer_count_packets(rx_pool(), size);
}

unsigned receive_available(unsigned link, unsigned size)
{
    LinkQuota *quota = &bulk.quotas[link];
    int space = 0;
    int packet = size + sizeof(ReceivePacket);
    if (quota->percent) {
        space = rx_bytes() * quota->percent / 100 - quota->used;
        if (space <= packet + packet / 2)
            return 0;
    }
    int available = receive_capacity(packet) * size;
    if (space && available >= space)
        available = (space / packet) * packet;
    return available;
}
