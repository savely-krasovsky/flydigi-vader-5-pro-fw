#include "include_lib/btstack/host.h"
#include "include_lib/btstack/channels.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/hci.h"
#include "sdk/btstack/host_acl.h"
#include "include_lib/btstack/host_event.h"
#include "include_lib/btstack/host_init.h"
#include "sdk/btstack/host_state.h"
#include "sdk/btstack/le_session.h"
#include "kernel/assert.h"
#include "kernel/heap.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include <string.h>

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
    BufferPool *events = buffer_init(host_state.driver->memory, EVENT_BYTES);
    host = host_state.driver;
    host->events = events;
    BR23_ASSERT(events);
    return host;
}

/* The arguments of HOST_ACL. The host task releases the packet. */
typedef struct {
    uint8_t *packet;
    uint32_t length;
} HostAcl;

_Static_assert(sizeof(HostAcl) == 8 && offsetof(HostAcl, length) == 4, "H4 ACL mailbox arguments");

/* HOST_EVENT and HOST_START have no argument. */
typedef union {
    uint32_t words[8];
    struct {
        uint32_t type;
        union {
            HostAcl acl;
            Semaphore *stop;
        };
    };
} HostInbox;

_Static_assert(sizeof(HostInbox) == 32 && offsetof(HostInbox, acl) == 4 &&
                   offsetof(HostInbox, stop) == 4,
               "Host task inbox");

/* Host and controller are tasks on the same CPU. An event is often on the stack
 * of its sender, so it is copied. An ACL packet changes its owner. */
int h4_write(unsigned type, const uint8_t *packet, unsigned size)
{
    uint16_t length = size;
    switch ((uint8_t)type) {
        case HCI_EVENT: {
            uint8_t *event = buffer_alloc(host_state.driver->events, length + 1);
            *event = length;
            memcpy(event + 1, packet, length);
            buffer_push(event);
            task_post(stack_name, HOST_EVENT, 0, NULL);
            break;
        }
        case HCI_ACL: {
            HostAcl acl = {(uint8_t *)packet, length};
            task_post(stack_name, HOST_ACL, sizeof acl / sizeof(uint32_t), &acl);
            break;
        }
        default:
            break;
    }
    return 0;
}

static void start_host(void)
{
    channels_reset();
    HciHost *host = host_state.ready ? host_state.driver : new_host();
    host->state = HOST_INITIALIZING;
    host->command = 0;
    host_initialize();
    host_state.ready = 1;
}

static void receive_acl(const HostAcl *acl)
{
    uint8_t *packet = acl->packet;
    /* The packet goes back to the pool of the link it came from, even if its
     * handle has changed meanwhile. */
    unsigned low = packet[0];
    unsigned high = packet[1];
    host_acl(packet, acl->length);
    unsigned handle = (low | high << 8) & HANDLE_MASK;
    if (handle >= LE_HANDLE_BASE)
        le_release_acl(packet);
    else
        classic_release_acl(packet);
}

void host_task(void)
{
    enum { STOP_TICKS = 10000 };
    HostInbox message;
    for (;;) {
        if (task_wait(message.words) != MESSAGE_RECEIVED)
            continue;
        if (message.type == HOST_EVENT) {
            uint8_t *packet = buffer_pop(host_state.driver->events);
            host_event(packet + 1);
            buffer_release(packet);
            continue;
        }
        switch (message.type) {
            case HOST_START:
                start_host();
                break;
            case HOST_ACL:
                receive_acl(&message.acl);
                break;
            case HOST_STOP:
                semaphore_post(message.stop);
                /* The task that asked for the stop deletes this one. */
                task_delay(STOP_TICKS);
                break;
            default:
                break;
        }
    }
}

void host_reset(void)
{
    host_state.ready = 0;
    le_session.enabled = 1;
}

void le_identify(const uint8_t classic[6])
{
    /* The two addresses differ in the last two octets. */
    enum { LE_ADDRESS_OFFSET = 34 };
    le_session.name_size = sizeof advertised_name;
    memcpy(&le_session.advertisement, &advertised_name, sizeof advertised_name);

    /* Each octet wraps independently. */
    memcpy(le_session.address, classic, sizeof le_session.address);
    le_session.address[4] = classic[4] + LE_ADDRESS_OFFSET;
    le_session.address[5] = classic[5] + LE_ADDRESS_OFFSET;
    le_set_public_address(le_session.address);
}

void le_set_local_key(const uint8_t key[16])
{
    memcpy(le_session.local_key, key, sizeof le_session.local_key);
}
