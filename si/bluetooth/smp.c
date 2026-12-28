#include "bluetooth/smp.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/smp_packets.h"
#include "bluetooth/controller.h"
#include "bluetooth/bytes.h"
#include "storage/records.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include <string.h>

/* The host copies individual wire fields one byte at a time. Keep these
 * distinct from the record and PDU snapshots taken by the ROM routines. */
static inline __attribute__((always_inline)) void copy_octets(void *output, const void *input,
                                                              unsigned count)
{
    uint8_t *to = output;
    const uint8_t *from = input;
    for (unsigned i = 0; i < count; ++i)
        to[i] = from[i];
}

static inline __attribute__((always_inline)) void send_security(uint8_t *reply, const void *packet,
                                                                unsigned size, const void *value)
{
    copy_octets(reply, packet, size);
    copy_octets(reply + H4_HANDLE, &controller.le_handle.value, sizeof controller.le_handle.value);
    /* Refresh the bearer and channel in the host copy of each H4 template. */
    reply[L2CAP_CHANNEL] = SMP_CID;
    reply[L2CAP_CHANNEL + 1] = 0;
    if (value)
        copy_octets(reply + SMP_VALUE, value, size - SMP_VALUE);
    controller_route_acl(reply + H4_HANDLE, size - H4_HANDLE);
}

static void pairing_request(const uint8_t *pdu, AclPrimary *reply)
{
    SmpState *state = &controller.smp;
    /* Publish the received PDU first. The second snapshot below uses
     * the features read back from the wire after this copy. */
    memcpy(&state->request, pdu, sizeof state->request);
    copy_octets(&state->peer, pdu + 1, sizeof state->peer);
    state->temporary_key_set = 0;
    bt_reverse_copy(controller.peer_address, state->address, sizeof state->address);
    for (unsigned i = 0; i < sizeof state->local_random; ++i)
        state->local_random[i] = 0;
    state->local = pairing_features.response.features;
    PairingPacket *packet = &reply->scratch->packet;
    packet->command = PAIRING_REQUEST;
    copy_octets(&packet->features, &state->peer, sizeof packet->features);
    memcpy(&state->request, packet, sizeof *packet);
    packet->command = PAIRING_RESPONSE;
    copy_octets(&packet->features, &state->local, sizeof packet->features);
    memcpy(&state->response, packet, sizeof *packet);
    if (!state->temporary_key_set)
        memset(state->temporary_key, 0, sizeof state->temporary_key);
    smp_confirm(state->local_random, controller.peer_address_type, state->local_confirm);
    send_security((*reply->main), catalog.pairing_features, sizeof catalog.pairing_features, NULL);
}

static void pairing_random(const uint8_t *random, uint8_t *reply, uint8_t *confirm)
{
    SmpState *state = &controller.smp;
    copy_octets(state->peer_random, random, sizeof state->peer_random);
    /* Bluetooth legacy s1 uses the low eight octets of each random. */
    memcpy(controller.local_key, state->peer_random, 8);
    memcpy(controller.local_key + 8, state->local_random, 8);
    smp_encrypt(controller.local_key, controller.local_key);
    smp_confirm(state->peer_random, controller.peer_address_type, confirm);
    send_security(reply, catalog.smp_random_reply, sizeof catalog.smp_random_reply,
                  state->local_random);
}

static inline __attribute__((always_inline)) void save_peer(LePeer *peer)
{
    copy_octets(peer->address, controller.remote_address, sizeof peer->address);
    copy_octets(peer->peer_key, controller.flashplay.peer_key, sizeof peer->peer_key);
    copy_octets(peer->local_key, controller.local_key, sizeof peer->local_key);
}

static void save_identity(const uint8_t *address, uint8_t history[sizeof(PeerHistory)])
{
    /* As in profiles_load_peers, a short read preserves the untouched
     * suffix of this byte record, including any missing header bytes. */
    enum {
        SIGNATURE = offsetof(PeerHistory, signature),
        LAST = offsetof(PeerHistory, last),
        PEERS = offsetof(PeerHistory, peers)
    };
    copy_octets(controller.remote_address, address, sizeof controller.remote_address);
    records_read(RECORD_LE_PEERS, history, sizeof(PeerHistory));
    memcpy(controller.le_peers, history + PEERS, sizeof controller.le_peers);
    uint8_t slot = history[SIGNATURE] == 0x55 ? history[LAST] : 0;
    controller.le_peer_slot = slot;
    /* SI compares only the first address. It publishes a new slot before
     * filling it, but resets the cursor after replacing slot zero. */
    if (!memcmp(controller.remote_address, controller.le_peers[0].address,
                sizeof controller.remote_address)) {
        save_peer(&controller.le_peers[0]);
        controller.le_peer_slot = slot = 0;
    } else if (history[SIGNATURE] == 0x55) {
        if (++slot >= LE_PEERS)
            slot = 0;
        controller.le_peer_slot = slot;
        save_peer(&controller.le_peers[slot]);
    } else {
        /* The empty-history and matched-address paths each fill slot zero. */
        save_peer(&controller.le_peers[0]);
        controller.le_peer_slot = slot = 0;
    }
    history[SIGNATURE] = 0x55;
    history[LAST] = slot;
    copy_octets(history + PEERS, controller.le_peers, sizeof controller.le_peers);
    records_write(RECORD_LE_PEERS, history, sizeof(PeerHistory));
}

void smp_receive(const uint8_t *pdu, AclReplies *replies)
{
    const uint8_t *value = pdu + 1;
    SmpState *state = &controller.smp;
    switch (pdu[0]) {
        case PAIRING_REQUEST:
            pairing_request(pdu, replies->primary);
            break;
        case PAIRING_CONFIRM:
            memcpy(state->peer_confirm, value, sizeof state->peer_confirm);
            send_security((*replies->primary->main), catalog.smp_confirm_reply,
                          sizeof catalog.smp_confirm_reply, state->local_confirm);
            break;
        case PAIRING_RANDOM:
            pairing_random(value, (*replies->primary->main), *replies->primary->main + SHORT_REPLY);
            break;
        case IDENTITY_INFORMATION:
            copy_octets(controller.flashplay.peer_key, value, sizeof controller.flashplay.peer_key);
            controller.profile_dirty = 1;
            break;
        case IDENTITY_ADDRESS_INFORMATION:
            save_identity(value + 1, replies->history);
            break;
    }
}
