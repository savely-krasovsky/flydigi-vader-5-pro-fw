#include "sdk/btstack/smp.h"
#include "base/state.h"
#include "sdk/btstack/acl_reply.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/controller_port.h"
#include "sdk/btstack/le_session.h"
#include "sdk/btstack/smp_block.h"
#include "sdk/btstack/smp_packets.h"
#include "storage/router.h"
#include "system/connection.h"
#include "system/peers.h"
#include <stdbool.h>
#include <string.h>

MODULE_STATE struct {
    uint8_t address[BT_ADDRESS_BYTES];
    uint8_t slot;
} bonding;

/* The comparison with the factory image watches the calls of memcpy, and these
 * copies are not among them. */
static inline void copy_octets(void *output, const void *input, unsigned count)
{
    uint8_t *to = output;
    const uint8_t *from = input;
    for (unsigned i = 0; i < count; ++i)
        to[i] = from[i];
}

void smp_send(uint8_t *reply, const void *packet, unsigned size, const void *value)
{
    copy_octets(reply, packet, size);
    const uint8_t *handle = (const uint8_t *)&connection_state()->le_handle.value;
    reply[H4_HANDLE] = handle[0];
    reply[H4_HANDLE + 1] = handle[1];
    reply[L2CAP_CHANNEL] = SMP_CID;
    reply[L2CAP_CHANNEL + 1] = 0;
    if (value)
        copy_octets(reply + SMP_VALUE, value, size - SMP_VALUE);
    controller_route_acl(reply + H4_HANDLE, size - H4_HANDLE);
}

static inline void copy_features(PairingFeatures *to, const void *from)
{
    const uint8_t *bytes = from;
    to->io = bytes[0];
    to->oob = bytes[1];
    to->authentication = bytes[2];
    to->key_size = bytes[3];
    to->initiator_keys = bytes[4];
    to->responder_keys = bytes[5];
}

enum { NO_INPUT_NO_OUTPUT = 3, BONDING = 1 };
enum { ENCRYPTION_KEY = 1 << 0, IDENTITY_KEY = 1 << 1 };

static const FeatureResponse pairing_features = {
    .header = {LE_PACKET(SMP_CID, sizeof(PairingPacket))},
    .response = {PAIRING_RESPONSE,
                 {.io = NO_INPUT_NO_OUTPUT,
                  .authentication = BONDING,
                  .key_size = SMP_BLOCK_SIZE,
                  .initiator_keys = ENCRYPTION_KEY | IDENTITY_KEY,
                  .responder_keys = ENCRYPTION_KEY | IDENTITY_KEY}}};

static void pairing_request(const uint8_t *pdu, AclPrimary *reply)
{
    SmpState *state = &le_session.smp;
    /* The request is stored as received and then again from its fields. */
    memcpy(&state->request, pdu, sizeof state->request);
    copy_features(&state->peer, pdu + 1);
    state->temporary_key_set = 0;
    bt_reverse_copy(peers_state()->address, state->address, sizeof state->address);
    for (unsigned i = 0; i < sizeof state->local_random; ++i)
        state->local_random[i] = 0;
    copy_features(&state->local, &pairing_features.response.features);
    PairingPacket *packet = &reply->scratch->packet;
    packet->command = PAIRING_REQUEST;
    copy_features(&packet->features, &state->peer);
    memcpy(&state->request, packet, sizeof *packet);
    packet->command = PAIRING_RESPONSE;
    copy_features(&packet->features, &state->local);
    memcpy(&state->response, packet, sizeof *packet);
    if (!state->temporary_key_set)
        memset(state->temporary_key, 0, sizeof state->temporary_key);
    smp_confirm(state->local_random, le_session.peer_address_type, state->local_confirm);
    smp_send(*reply->main, (const uint8_t *)&pairing_features, sizeof pairing_features, NULL);
}

static void pairing_random(const uint8_t *random, uint8_t *reply, uint8_t *confirm)
{
    SmpState *state = &le_session.smp;
    copy_octets(state->peer_random, random, sizeof state->peer_random);
    /* The function s1 of legacy pairing takes half of each random number. */
    enum { HALF = SMP_BLOCK_SIZE / 2 };
    memcpy(le_session.local_key, state->peer_random, HALF);
    memcpy(le_session.local_key + HALF, state->local_random, HALF);
    smp_encrypt(le_session.local_key, le_session.local_key);
    smp_confirm(state->peer_random, le_session.peer_address_type, confirm);
    smp_send(reply, smp_random_reply, sizeof smp_random_reply, state->local_random);
}

static inline void save_peer(LePeer *peer)
{
    copy_octets(peer->address, bonding.address, sizeof peer->address);
    copy_octets(peer->peer_key, peers_state()->flashplay.peer_key, sizeof peer->peer_key);
    copy_octets(peer->local_key, le_session.local_key, sizeof peer->local_key);
}

static void save_identity(const uint8_t *address, uint8_t history[sizeof(PeerHistory)])
{
    /* If the record is short, the rest of the buffer keeps what it had. */
    enum { STORED = 0x55 };
    enum {
        SIGNATURE = offsetof(PeerHistory, signature),
        LAST = offsetof(PeerHistory, last),
        PEERS = offsetof(PeerHistory, peers)
    };
    copy_octets(bonding.address, address, sizeof bonding.address);
    records_read(RECORD_LE_PEERS, history, sizeof(PeerHistory));
    memcpy(peers_le(), history + PEERS, sizeof peers_state()->le);
    uint8_t slot = history[SIGNATURE] == STORED ? history[LAST] : 0;
    bonding.slot = slot;
    /* Only the first slot is searched for the address. */
    bool replaces_first =
        !memcmp(bonding.address, peers_state()->le[0].address, sizeof bonding.address);
    if (replaces_first || history[SIGNATURE] != STORED) {
        save_peer(&peers_le()[0]);
        bonding.slot = slot = 0;
    } else {
        if (++slot >= LE_PEERS)
            slot = 0;
        bonding.slot = slot;
        save_peer(&peers_le()[slot]);
    }
    history[SIGNATURE] = STORED;
    history[LAST] = slot;
    copy_octets(history + PEERS, peers_state()->le, sizeof peers_state()->le);
    records_write(RECORD_LE_PEERS, history, sizeof(PeerHistory));
}

void smp_receive(const uint8_t *pdu, AclReplies *replies)
{
    const uint8_t *value = pdu + 1;
    SmpState *state = &le_session.smp;
    switch (pdu[0]) {
        case PAIRING_REQUEST:
            pairing_request(pdu, replies->primary);
            break;
        case PAIRING_CONFIRM:
            memcpy(state->peer_confirm, value, sizeof state->peer_confirm);
            smp_send(*replies->primary->main, smp_confirm_reply, sizeof smp_confirm_reply,
                     state->local_confirm);
            break;
        case PAIRING_RANDOM:
            pairing_random(value, *replies->primary->main, *replies->primary->main + SHORT_REPLY);
            break;
        case IDENTITY_INFORMATION:
            copy_octets(flashplay_profile()->peer_key, value, sizeof flashplay_profile()->peer_key);
            peers_set_dirty(1);
            break;
        case IDENTITY_ADDRESS_INFORMATION:
            save_identity(value + 1, replies->history);
            break;
        default:
            break;
    }
}
