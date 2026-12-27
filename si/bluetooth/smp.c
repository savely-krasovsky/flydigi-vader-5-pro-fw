#include "bluetooth/smp.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/controller.h"
#include "bluetooth/bytes.h"
#include "storage/records.h"
#include "reconstruction/ram.h"
#include <string.h>

enum {
    PAIRING_REQUEST = 1,
    PAIRING_RESPONSE,
    PAIRING_CONFIRM,
    PAIRING_RANDOM,
    ENCRYPTION_INFORMATION = 6,
    CENTRAL_IDENTIFICATION,
    IDENTITY_INFORMATION,
    IDENTITY_ADDRESS_INFORMATION
};

typedef struct {
    uint8_t header[9];
    PairingPacket response;
} FeatureResponse;

static const FeatureResponse pairing_features = {
    .header = {LE_PACKET(SMP_CID, sizeof(PairingPacket))},
    .response = {
        PAIRING_RESPONSE,
        {.io = 3, .authentication = 1, .key_size = 16, .initiator_keys = 3, .responder_keys = 3}}};

/* Each variable-length template uses a prefix of the same sample value.
 * The sender replaces every octet of that field before passing it to HCI. */
#define SAMPLE_ADDRESS    0x1b, 0xf7, 0x9b, 0xed, 0x36, 0xe8, 0x7c
#define SAMPLE_IDENTIFIER SAMPLE_ADDRESS, 0x00, 0x7d, 0x2e
#define SAMPLE_BLOCK      SAMPLE_IDENTIFIER, 0x2f, 0x89, 0x78, 0x5c, 0xeb, 0x22

const uint8_t smp_address_reply[] = {LE_PACKET(SMP_CID, 8), IDENTITY_ADDRESS_INFORMATION,
                                     SAMPLE_ADDRESS};
const uint8_t smp_central_reply[] = {LE_PACKET(SMP_CID, 11), CENTRAL_IDENTIFICATION,
                                     SAMPLE_IDENTIFIER};
const uint8_t smp_identity_reply[] = {LE_PACKET(SMP_CID, 17), IDENTITY_INFORMATION, SAMPLE_BLOCK};
const uint8_t smp_encryption_reply[] = {LE_PACKET(SMP_CID, 17), ENCRYPTION_INFORMATION,
                                        SAMPLE_BLOCK};
static const uint8_t smp_random_reply[] = {LE_PACKET(SMP_CID, 17), PAIRING_RANDOM, SAMPLE_BLOCK};
static const uint8_t smp_confirm_reply[] = {LE_PACKET(SMP_CID, 17), PAIRING_CONFIRM, SAMPLE_BLOCK};

_Static_assert(sizeof(FeatureResponse) == 16 && offsetof(FeatureResponse, response) == 9,
               "SMP feature response");
_Static_assert(sizeof(smp_address_reply) == SMP_VALUE + 7 &&
                   sizeof(smp_central_reply) == SMP_VALUE + 10 &&
                   sizeof(smp_identity_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_encryption_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_random_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_confirm_reply) == SMP_VALUE + 16,
               "SMP variable fields");

/* The host copies individual wire fields one byte at a time. Keep these
 * distinct from the record and PDU snapshots taken by the ROM routines. */
static void copy_octets(void *output, const void *input, unsigned count)
{
    uint8_t *to = output;
    const uint8_t *from = input;
    for (unsigned i = 0; i < count; ++i)
        to[i] = from[i];
}

static void send_security(const void *packet, unsigned size, const void *value)
{
    uint8_t reply[SHORT_REPLY];
    copy_octets(reply, packet, size);
    copy_octets(reply + H4_HANDLE, &controller.le_handle.value, sizeof controller.le_handle.value);
    if (value)
        copy_octets(reply + SMP_VALUE, value, size - SMP_VALUE);
    controller_route_acl(reply + H4_HANDLE, size - H4_HANDLE);
}

static void pairing_request(const uint8_t *features)
{
    SmpState *state = &controller.smp;
    copy_octets(&state->peer, features, sizeof state->peer);
    state->temporary_key_set = 0;
    bt_reverse(controller.peer_address, state->address, sizeof state->address);
    for (unsigned i = 0; i < sizeof state->local_random; ++i)
        state->local_random[i] = 0;
    state->local = pairing_features.response.features;
    PairingPacket packet = {.command = PAIRING_REQUEST};
    copy_octets(&packet.features, &state->peer, sizeof packet.features);
    memcpy(&state->request, &packet, sizeof packet);
    packet.command = PAIRING_RESPONSE;
    copy_octets(&packet.features, &state->local, sizeof packet.features);
    memcpy(&state->response, &packet, sizeof packet);
    if (!state->temporary_key_set)
        memset(state->temporary_key, 0, sizeof state->temporary_key);
    smp_confirm(state->local_random, controller.peer_address_type, state->local_confirm);
    send_security(&pairing_features, sizeof pairing_features, NULL);
}

static void pairing_random(const uint8_t *random)
{
    SmpState *state = &controller.smp;
    copy_octets(state->peer_random, random, sizeof state->peer_random);
    /* Bluetooth legacy s1 uses the low eight octets of each random. */
    memcpy(controller.local_key, state->peer_random, 8);
    memcpy(controller.local_key + 8, state->local_random, 8);
    smp_encrypt(controller.local_key, controller.local_key);
    uint8_t confirm[16];
    smp_confirm(state->peer_random, controller.peer_address_type, confirm);
    send_security(smp_random_reply, sizeof smp_random_reply, state->local_random);
}

static void save_peer(LePeer *peer)
{
    copy_octets(peer->address, controller.remote_address, sizeof peer->address);
    copy_octets(peer->peer_key, controller.flashplay.peer_key, sizeof peer->peer_key);
    copy_octets(peer->local_key, controller.local_key, sizeof peer->local_key);
}

static void save_identity(const uint8_t *address)
{
    PeerHistory history;
    copy_octets(controller.remote_address, address, sizeof controller.remote_address);
    records_read(RECORD_LE_PEERS, &history, sizeof history);
    memcpy(controller.le_peers, history.peers, sizeof history.peers);
    uint8_t slot = history.signature == 0x55 ? history.last : 0;
    controller.le_peer_slot = slot;
    /* SI compares only the first address. It publishes a new slot before
     * filling it, but resets the cursor after replacing slot zero. */
    if (memcmp(controller.remote_address, controller.le_peers[0].address,
               sizeof controller.remote_address) &&
        history.signature == 0x55) {
        if (++slot >= LE_PEERS)
            slot = 0;
        controller.le_peer_slot = slot;
        save_peer(&controller.le_peers[slot]);
    } else {
        save_peer(&controller.le_peers[0]);
        controller.le_peer_slot = slot = 0;
    }
    history.signature = 0x55;
    history.last = slot;
    copy_octets(history.peers, controller.le_peers, sizeof history.peers);
    records_write(RECORD_LE_PEERS, &history, sizeof history);
}

void smp_receive(const uint8_t *pdu)
{
    const uint8_t *value = pdu + 1;
    SmpState *state = &controller.smp;
    switch (pdu[0]) {
        case PAIRING_REQUEST:
            pairing_request(value);
            break;
        case PAIRING_CONFIRM:
            memcpy(state->peer_confirm, value, sizeof state->peer_confirm);
            send_security(smp_confirm_reply, sizeof smp_confirm_reply, state->local_confirm);
            break;
        case PAIRING_RANDOM:
            pairing_random(value);
            break;
        case IDENTITY_INFORMATION:
            copy_octets(controller.flashplay.peer_key, value, sizeof controller.flashplay.peer_key);
            controller.profile_dirty = 1;
            break;
        case IDENTITY_ADDRESS_INFORMATION:
            save_identity(value + 1);
            break;
    }
}
