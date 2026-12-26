#include "bluetooth/le_config.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_service.h"
#include "reconstruction/ram.h"
#include <string.h>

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

uint8_t le_accept_count;

void le_set_public_address(void)
{
    memcpy(le_info.public_address, controller.le_address, sizeof le_info.public_address);
}

void le_accept_init(void)
{
    le_accept_count = 0;
    le_info.accept_list.next = le_info.accept_list.previous = &le_info.accept_list;
}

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
    /* The controller copies three words from the command slot, then
     * immediately overwrites the third word with the next pointer. */
    memcpy(peer, parameters, 3 * sizeof(uint32_t));
    peer->handle = 0;
    ListHead *head = &le_info.accept_list;
    peer->entry.next = head->next;
    peer->entry.previous = head;
    head->next->previous = &peer->entry;
    head->next = &peer->entry;
    ++le_accept_count;
    bt_format_address(peer->peer.address);
}

int le_accept_remove(const uint8_t *parameters)
{
    ListHead *head = &le_info.accept_list;
    ListHead *next;
    for (ListHead *entry = head->next; entry != head; entry = next) {
        next = entry->next;
        AcceptEntry *peer = (AcceptEntry *)((uint8_t *)entry - offsetof(AcceptEntry, entry));
        const uint8_t *address = peer->peer.address;
        if (!memcmp(parameters + 1, address, 6)) {
            --le_accept_count;
            entry->next->previous = entry->previous;
            entry->previous->next = entry->next;
            entry->next = entry->previous = entry;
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

int le_read_channels(uint8_t channels[5], const uint8_t *parameters)
{
    LeLink *link = le_find(bt_read16(parameters, 0) & HANDLE_MASK);
    if (!link)
        return 2;
    memcpy(channels, link->parameters.channels, 5);
    return 0;
}

LeDefaultLength le_default_length;

void le_write_default_length(const uint8_t *parameters)
{
    le_default_length.octets = bt_read16(parameters, 0);
    le_default_length.time = bt_read16(parameters, 2);
}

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
