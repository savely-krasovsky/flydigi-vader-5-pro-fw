#include "sdk/btctrler/le_config.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/controller.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_adv.h"
#include "sdk/btctrler/le_adv_radio.h"
#include "sdk/btctrler/le_length.h"
#include "sdk/btctrler/le_scheduler.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/le_worker.h"
#include "kernel/assert.h"
#include <string.h>

/* A link in the central role would hand its control PDUs to this. */
const LeDelivery le_central_control = NULL;

enum { FEATURE_ENCRYPTION = 1 << 0, FEATURE_DATA_LENGTH = 1 << 5 };
enum { ACCEPT_CAPACITY = 25 };

LeInfo le_info = {
    .version_info = {6, 15, 0, 9, 0x61},
    .version = 8,
    .manufacturer = 120,
    .subversion = 1906,
    .supported_states = {0xff, 0xff, 0xff, 0x1f},
    .tx_power = 1,
    .accept_capacity = ACCEPT_CAPACITY,
    .resolving_capacity = 1,
};

/* The value keeps the variable in a section of its own. Without one the pragma
 * below would apply to it too. */
uint8_t le_accept_count = 0;

#pragma bss_seg(".ble_ll_bss")
LeLayer le_layer;
static uint8_t le_event_memory[512];
uint8_t le_request_rejected;

void le_set_public_address(const uint8_t address[6])
{
    memcpy(le_info.public_address, address, sizeof le_info.public_address);
}

void le_accept_init(void)
{
    le_accept_count = 0;
    le_info.accept_list.next = &le_info.accept_list;
    le_info.accept_list.previous = &le_info.accept_list;
}

void le_start(void)
{
    enum { ACL_PACKETS = 8 };
    LeLayer *layer = &le_layer;
    layer->event_memory = le_event_memory;
    layer->links.next = &layer->links;
    layer->links.previous = &layer->links;
    le_accept_init();
    le_info.resolving_list.next = &le_info.resolving_list;
    le_info.resolving_list.previous = &le_info.resolving_list;

    uint16_t octets = le_suggested_tx_octets;
    if (!octets)
        octets = LE_MAX_PAYLOAD;
    if (octets > LE_MAX_PAYLOAD)
        octets = LE_MAX_PAYLOAD;
    le_initial_tx_octets = octets;

    uint16_t time = le_suggested_tx_time;
    if (!time)
        time = LE_MAX_TIME_US;
    if (time > LE_MAX_TIME_US)
        time = LE_MAX_TIME_US;
    le_initial_tx_time = time;

    layer->events = packet_pool_init(layer->event_memory, sizeof le_event_memory);
    BR23_ASSERT(layer->events);
    le_radio_start();
    worker_register(&layer->worker, le_worker_name, le_process, &controller_workers);
    const uint32_t features = FEATURE_ENCRYPTION | FEATURE_DATA_LENGTH;
    memcpy(le_info.features, &features, sizeof features);
    le_info.manufacturer = hci_info.manufacturer;
    le_info.version = hci_info.hci_version;
    le_info.acl_packets = ACL_PACKETS;
    le_info.acl_size = LE_MIN_PAYLOAD;
}

typedef struct {
    LeAddress peer;
    ListHead entry;
    uint16_t handle;
} AcceptEntry;

_Static_assert(sizeof(AcceptEntry) == 20 && offsetof(AcceptEntry, entry) == 8, "LE accept list");

void le_accept_add(const uint8_t *parameters)
{
    if (le_accept_count == ACCEPT_CAPACITY)
        return;
    AcceptEntry *peer = le_allocate(sizeof *peer);
    BR23_ASSERT(peer);
    /* The address and, up to a whole number of words, some of the link,
     * which is set below. */
    memcpy(peer, parameters, 3 * sizeof(uint32_t));
    peer->handle = 0;
    ListHead *head = &le_info.accept_list;
    ListHead *first = head->next;
    first->previous = &peer->entry;
    peer->entry.next = first;
    peer->entry.previous = head;
    head->next = &peer->entry;
    ++le_accept_count;
    bt_format_address(peer->peer.address);
}

/* The cursor of the search is a record, also at the end of the list, where it
 * points into LeInfo. */
_Static_assert(offsetof(LeInfo, accept_list) >= offsetof(AcceptEntry, entry) &&
                   _Alignof(AcceptEntry) == _Alignof(ListHead),
               "LE accept-list cursor");

static inline uint8_t *accept_next(const ListHead *link)
{
    return (uint8_t *)link->next - offsetof(AcceptEntry, entry);
}

uint8_t le_accept_remove(const uint8_t *parameters)
{
    ListHead *head = &le_info.accept_list;
    uint8_t *cursor = accept_next(head);
    while (cursor + offsetof(AcceptEntry, entry) != (uint8_t *)head) {
        AcceptEntry *peer = (AcceptEntry *)cursor;
        cursor = accept_next(&peer->entry);
        const uint8_t *address = peer->peer.address;
        if (!memcmp(parameters + 1, address, BT_ADDRESS_BYTES)) {
            --le_accept_count;
            list_unlink(&peer->entry);
            bt_format_address(address);
            le_release(peer);
        }
        /* This reads the record after its release. The heap may have put a
         * link in its first word by now. */
        if (!memcmp(parameters + 1, address, BT_ADDRESS_BYTES) && peer->peer.kind == parameters[0])
            return 0;
    }
    return HCI_INVALID_PARAMETERS;
}

uint8_t le_read_channels(uint8_t channels[5], const uint8_t *parameters)
{
    LeLink *link = le_find(bt_read16(parameters, 0) & HANDLE_MASK);
    if (!link)
        return HCI_UNKNOWN_CONNECTION;
    memcpy(channels, link->parameters.channels, sizeof link->parameters.channels);
    return 0;
}

void le_write_default_length(const uint8_t *parameters)
{
    le_suggested_tx_octets = bt_read16(parameters, 0);
    le_suggested_tx_time = bt_read16(parameters, 2);
}

const LeAddress *le_accepted(unsigned kind, const uint8_t address[6])
{
    ListHead *head = &le_info.accept_list;
    for (ListHead *item = head->next; item != head; item = item->next) {
        const AcceptEntry *entry = (AcceptEntry *)((uint8_t *)item - offsetof(AcceptEntry, entry));
        if (!memcmp(address, entry->peer.address, BT_ADDRESS_BYTES) && entry->peer.kind == kind)
            return &entry->peer;
    }
    return NULL;
}

void le_filter_request(const struct LeReceive *packet)
{
    /* The two bits of the advertising filter policy. */
    enum { FILTER_SCAN = 1, FILTER_CONNECTION = 2 };
    unsigned kind = packet->header & LE_TYPE;
    BR23_ASSERT(kind == SCAN_REQ || kind == CONNECT_IND);
    le_request_rejected = 0;
    if ((advertising->parameters.filter & FILTER_SCAN) && (packet->header & LE_TYPE) == SCAN_REQ &&
        !le_accepted(packet->tx_random, packet->payload))
        le_request_rejected = 1;
    if ((advertising->parameters.filter & FILTER_CONNECTION) &&
        (packet->header & LE_TYPE) == CONNECT_IND &&
        !le_accepted(packet->tx_random, packet->payload))
        le_request_rejected = 1;
}
