#include "sdk/btstack/smp.h"
#include "sdk/btstack/acl_reply.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/bond_store.h"
#include "include_lib/btctrler/controller_port.h"
#include "sdk/btstack/le_session.h"
#include "sdk/btstack/smp_block.h"
#include "sdk/btstack/smp_packets.h"
#include "system/connection.h"
#include <string.h>

void smp_send(uint8_t *reply, const void *packet, unsigned size, const void *value)
{
    bt_copy_octets(reply, packet, size);
    const uint8_t *handle = (const uint8_t *)&connection_state()->le_handle.value;
    reply[H4_HANDLE] = handle[0];
    reply[H4_HANDLE + 1] = handle[1];
    reply[L2CAP_CHANNEL] = SMP_CID;
    reply[L2CAP_CHANNEL + 1] = 0;
    if (value)
        bt_copy_octets(reply + SMP_VALUE, value, size - SMP_VALUE);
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
    bt_reverse_copy(le_bond_address(), state->address, sizeof state->address);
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
    bt_copy_octets(state->peer_random, random, sizeof state->peer_random);
    /* The function s1 of legacy pairing takes half of each random number. */
    enum { HALF = SMP_BLOCK_SIZE / 2 };
    memcpy(le_session.local_key, state->peer_random, HALF);
    memcpy(le_session.local_key + HALF, state->local_random, HALF);
    smp_encrypt(le_session.local_key, le_session.local_key);
    smp_confirm(state->peer_random, le_session.peer_address_type, confirm);
    smp_send(reply, smp_random_reply, sizeof smp_random_reply, state->local_random);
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
            le_bond_set_identity(value);
            break;
        case IDENTITY_ADDRESS_INFORMATION:
            le_bond_save(value + 1, le_session.local_key, replies->bond_workspace);
            break;
        default:
            break;
    }
}
