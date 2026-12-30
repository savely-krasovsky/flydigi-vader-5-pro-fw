#include "btstack/host.h"
#include "btstack/channels.h"
#include "btctrler/controller_port.h"
#include "btstack/host_acl.h"
#include "btstack/host_event.h"
#include "btstack/host_init.h"
#include "btstack/host_state.h"
#include "btstack/le_session.h"
#include "btstack/product.h"
#include "kernel/assert.h"
#include "system/malloc.h"
#include "system/generic/lbuf.h"
#include <string.h>

/* Only the host task consumes queued events. */
enum { EVENT_CHANNEL = 1 };

HostState host_state;

/* host_state.driver is read again after each call, because another task may
 * have replaced it. */
static HciHost *new_host(void)
{
    enum { ARENA_BYTES = 2048, EVENT_BYTES = 512 };
    HciHost *host = malloc(sizeof *host);
    host_state.driver = host;
    BR23_ASSERT(host);
    memset(host, 0, sizeof *host);
    void *arena = malloc(ARENA_BYTES);
    host_state.driver->memory = arena;
    BR23_ASSERT(arena);
    memset(arena, 0, ARENA_BYTES);
    struct lbuff_head *events =
        lbuf_init(host_state.driver->memory, EVENT_BYTES, sizeof(uint32_t), 0);
    host = host_state.driver;
    host->events = events;
    BR23_ASSERT(events);
    return host;
}

void host_open(void)
{
    channels_reset();
    HciHost *host = host_state.ready ? host_state.driver : new_host();
    host->state = HOST_INITIALIZING;
    host->command = 0;
    host_initialize();
    host_state.ready = 1;
}

void host_queue_event(const uint8_t *packet, uint16_t length)
{
    uint8_t *event = lbuf_alloc(host_state.driver->events, length + 1);
    *event = length;
    memcpy(event + 1, packet, length);
    lbuf_push(event, EVENT_CHANNEL);
}

void host_receive_event(void)
{
    uint8_t *packet = lbuf_pop(host_state.driver->events, EVENT_CHANNEL);
    host_event(packet + 1);
    lbuf_free(packet);
}

void host_receive_acl(uint8_t *packet, uint16_t length)
{
    /* The packet goes back to the pool of the link it came from, even if its
     * handle has changed meanwhile. */
    unsigned low = packet[0];
    unsigned high = packet[1];
    host_acl(packet, length);
    unsigned handle = (low | high << 8) & HANDLE_MASK;
    if (handle >= LE_HANDLE_BASE)
        le_release_acl(packet);
    else
        classic_release_acl(packet);
}

void host_reset(void)
{
    host_state.ready = 0;
    le_session.enabled = 1;
}

void le_identify(const uint8_t classic[6])
{
    le_session.name_size = le_advertising.name_size;
    memcpy(&le_session.advertisement, le_advertising.name, le_session.name_size);
    le_derive_address(le_session.address, classic);
    le_set_public_address(le_session.address);
}

void le_set_local_key(const uint8_t key[16])
{
    memcpy(le_session.local_key, key, sizeof le_session.local_key);
}
