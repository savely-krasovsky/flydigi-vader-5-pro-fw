#include "bluetooth/le_config.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/controller.h"
#include "bluetooth/le_adv.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_rx.h"
#include "bluetooth/le_scheduler.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_worker.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/assert.h"
#include <string.h>

/* BR23 gates the Central role's LL control handler on the build's LE
 * configuration. This image delivers only ACL data on that path. */
const LeDelivery le_central_control = NULL;

LeInfo le_info = {
    .version_info = {6, 15, 0, 9, 0x61},
    .version = 8,
    .manufacturer = 120,
    .subversion = 1906,
    .supported_states = {0xff, 0xff, 0xff, 0x1f},
    .tx_power = 1,
    .accept_capacity = 25,
    .resolving_capacity = 1,
};

/* The transport reads the two suggestions directly. The connection
 * handler consumes the two limits prepared at startup. */
uint16_t le_suggested_tx_octets, le_suggested_tx_time;
uint16_t le_initial_tx_octets, le_initial_tx_time;

uint8_t le_accept_count;
static uint8_t le_event_memory[512];

void le_set_public_address(void)
{
    memcpy(le_info.public_address, controller.le_address, sizeof le_info.public_address);
}

/* Resetting the accept list is a short call from link-layer startup. */
#pragma code_seg(".text.le.host")
void le_accept_init(void)
{
    le_accept_count = 0;
    le_info.accept_list.next = &le_info.accept_list;
    le_info.accept_list.previous = &le_info.accept_list;
}

void le_start(void)
{
    le_layer.event_memory = le_event_memory;
    le_layer.links.next = &le_layer.links;
    le_layer.links.previous = &le_layer.links;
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

    le_layer.events = packet_pool_init(le_layer.event_memory, sizeof le_event_memory);
    BR23_ASSERT(le_layer.events);
    le_radio_start();
    worker_register(&le_layer.worker, catalog.le_worker_name, le_process, &controller_workers);
    memcpy(le_info.features, &catalog.literals.le_features, sizeof catalog.literals.le_features);
    le_info.manufacturer = hci_info.manufacturer;
    le_info.version = hci_info.hci_version;
    le_info.acl_packets = 8;
    le_info.acl_size = 27;
}
#pragma code_seg()

typedef struct {
    LeAddress peer;
    ListHead entry;
    uint16_t handle;
} AcceptEntry;

_Static_assert(sizeof(AcceptEntry) == 20 && offsetof(AcceptEntry, entry) == 8, "LE accept list");

void le_accept_add(const uint8_t *parameters)
{
    if (le_accept_count == 25)
        return;
    AcceptEntry *peer = le_allocate(sizeof *peer);
    BR23_ASSERT(peer);
    /* The controller copies three words from the command slot, then
     * immediately overwrites the third word with the next pointer. */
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

/* The end cursor lies within LeInfo. Check the link position before
 * interpreting any bytes as an accept-list record. */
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
        if (!memcmp(parameters + 1, address, 6)) {
            --le_accept_count;
            list_unlink(&peer->entry);
            bt_format_address(address);
            le_release(peer);
        }
        /* SI checks the slot again after releasing it. The heap may have
         * overlaid the first word with a free-list link by this point. */
        if (!memcmp(parameters + 1, address, 6) && peer->peer.kind == parameters[0])
            return 0;
    }
    return 0x12;
}

uint8_t le_read_channels(uint8_t channels[5], const uint8_t *parameters)
{
    LeLink *link = le_find(bt_read16(parameters, 0) & HANDLE_MASK);
    if (!link)
        return 2;
    memcpy(channels, link->parameters.channels, 5);
    return 0;
}

void le_write_default_length(const uint8_t *parameters)
{
    le_suggested_tx_octets = bt_read16(parameters, 0);
    le_suggested_tx_time = bt_read16(parameters, 2);
}

/* Both filter policies call the adjacent accept-list lookup. */
#pragma code_seg(".text.le.filter")
const LeAddress *le_accepted(unsigned kind, const uint8_t address[6])
{
    ListHead *head = &le_info.accept_list;
    for (ListHead *item = head->next; item != head; item = item->next) {
        const AcceptEntry *entry = (AcceptEntry *)((uint8_t *)item - offsetof(AcceptEntry, entry));
        if (!memcmp(address, entry->peer.address, 6) && entry->peer.kind == kind)
            return &entry->peer;
    }
    return NULL;
}

uint8_t le_request_rejected;

void le_filter_request(const struct LeReceive *packet)
{
    unsigned kind = packet->header & LE_TYPE;
    BR23_ASSERT(kind == SCAN_REQ || kind == CONNECT_IND);
    le_request_rejected = 0;
    if ((advertising->parameters.filter & 1) && (packet->header & LE_TYPE) == SCAN_REQ &&
        !le_accepted((packet->header >> 7) & 1, packet->payload))
        le_request_rejected = 1;
    if ((advertising->parameters.filter & 2) && (packet->header & LE_TYPE) == CONNECT_IND &&
        !le_accepted((packet->header >> 7) & 1, packet->payload))
        le_request_rejected = 1;
}
