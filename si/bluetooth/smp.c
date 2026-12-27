#include "bluetooth/smp.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/aes128.h"
#include "bluetooth/controller.h"
#include "bluetooth/bytes.h"
#include "storage/records.h"
#include "system/task.h"
#include "reconstruction/ram.h"
#include <string.h>

static void reverse_block(uint8_t block[16])
{
    for (unsigned i = 0; i < 8; i++) {
        uint8_t value = block[i];
        block[i] = block[15 - i];
        block[15 - i] = value;
    }
}

static void xor_block(const uint8_t first[16], const uint8_t second[16], uint8_t result[16])
{
    for (uint16_t i = 0; i < 16; i++)
        result[i] = first[i] ^ second[i];
}

static void copy_reversed(uint8_t output[16], const uint8_t input[16])
{
    for (uint16_t i = 0; i < 16; i++)
        output[i] = input[15 - i];
}

/* Bluetooth Core, Vol 3, Part H, e. HCI and SMP put the least significant
 * octet first, while the software AES interface takes network byte order. */
static int encrypt(const uint8_t key[16], const uint8_t input[16], uint8_t output[16])
{
    Aes128 context;
    uint8_t block[16];
    copy_reversed(block, key);
    if (!aes128_init(&context, block))
        return -1;
    copy_reversed(block, input);
    if (!aes128_encrypt(output, block, &context))
        return -1;
    reverse_block(output);
    return 0;
}

int smp_encrypt(const uint8_t input[16], uint8_t output[16])
{
    return encrypt(controller.smp.temporary_key, input, output);
}

/* c1 for the responder. Both seven-byte PDUs include the command code. */
int smp_confirm(const uint8_t random[16], uint8_t address_type, uint8_t confirm[16])
{
    const SmpState *state = &controller.smp;
    uint8_t first[16] = {address_type, 0};
    memcpy(first + 2, &state->request, sizeof state->request);
    memcpy(first + 9, &state->response, sizeof state->response);
    xor_block(random, first, confirm);
    if (smp_encrypt(confirm, confirm))
        return -1;

    uint8_t second[16] = {0};
    memcpy(second, controller.le_address, 6);
    memcpy(second + 6, state->address, 6);
    xor_block(confirm, second, confirm);
    return smp_encrypt(confirm, confirm);
}

/* Bluetooth privacy ah. The address was converted to display order on
 * receipt. Paired identity keys in the peer history are in SMP order. */
void smp_select_peer(void)
{
    const uint8_t *address = controller.peer_address;
    uint8_t random[16] = {address[2], address[1], address[0]};
    uint8_t hash[16];
    for (unsigned i = 0; i < LE_PEERS; i++) {
        const LePeer *peer = &controller.le_peers[i];
        if (encrypt(peer->peer_key, random, hash))
            continue;
        if (hash[0] != address[5] || hash[1] != address[4] || hash[2] != address[3])
            continue;
        FlashplayProfile *profile = &controller.flashplay;
        memcpy(profile->peer_key, peer->peer_key, sizeof profile->peer_key);
        memcpy(controller.local_key, peer->local_key, sizeof controller.local_key);
        memcpy(profile->local_key, controller.local_key, sizeof profile->local_key);
        memcpy(profile->identity_key, controller.local_key, sizeof profile->identity_key);
        return;
    }
}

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

static const uint8_t smp_address_reply[] = {LE_PACKET(SMP_CID, 8), IDENTITY_ADDRESS_INFORMATION,
                                            SAMPLE_ADDRESS};
static const uint8_t smp_central_reply[] = {LE_PACKET(SMP_CID, 11), CENTRAL_IDENTIFICATION,
                                            SAMPLE_IDENTIFIER};
static const uint8_t smp_identity_reply[] = {LE_PACKET(SMP_CID, 17), IDENTITY_INFORMATION,
                                             SAMPLE_BLOCK};
static const uint8_t smp_encryption_reply[] = {LE_PACKET(SMP_CID, 17), ENCRYPTION_INFORMATION,
                                               SAMPLE_BLOCK};
static const uint8_t smp_random_reply[] = {LE_PACKET(SMP_CID, 17), PAIRING_RANDOM, SAMPLE_BLOCK};
static const uint8_t smp_confirm_reply[] = {LE_PACKET(SMP_CID, 17), PAIRING_CONFIRM, SAMPLE_BLOCK};

enum { H4_HANDLE = 1, SMP_VALUE = 10 };
_Static_assert(sizeof(FeatureResponse) == 16 && offsetof(FeatureResponse, response) == 9,
               "SMP feature response");
_Static_assert(sizeof(smp_address_reply) == SMP_VALUE + 7 &&
                   sizeof(smp_central_reply) == SMP_VALUE + 10 &&
                   sizeof(smp_identity_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_encryption_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_random_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_confirm_reply) == SMP_VALUE + 16,
               "SMP variable fields");

static void send_security(const void *packet, unsigned size, const void *value)
{
    uint8_t reply[SMP_VALUE + 16];
    memcpy(reply, packet, size);
    reply[H4_HANDLE] = controller.le_handle.value;
    reply[H4_HANDLE + 1] = controller.le_handle.value >> 8;
    if (value)
        memcpy(reply + SMP_VALUE, value, size - SMP_VALUE);
    controller_route_acl(reply + H4_HANDLE, size - H4_HANDLE);
}

void smp_distribute(void)
{
    FlashplayProfile *profile = &controller.flashplay;
    profile->signature = 0x55;
    profile->flags = 0xaa;
    memcpy(profile->local_key, controller.local_key, sizeof profile->local_key);
    memcpy(profile->identity_key, controller.local_key, sizeof profile->identity_key);
    controller.profile_dirty = 1;

    /* This peripheral uses the same local value in the two key PDUs.
     * The central identification has a zero EDIV and eight random octets. */
    send_security(smp_encryption_reply, sizeof smp_encryption_reply, controller.local_key);
    task_delay(1);
    uint8_t identification[10] = {0};
    memcpy(identification + 2, controller.local_key, 8);
    send_security(smp_central_reply, sizeof smp_central_reply, identification);
    task_delay(1);
    send_security(smp_identity_reply, sizeof smp_identity_reply, controller.local_key);
    task_delay(1);
    uint8_t identity[7] = {0};
    memcpy(identity + 1, controller.le_address, sizeof controller.le_address);
    send_security(smp_address_reply, sizeof smp_address_reply, identity);
    task_delay(1);
}

static void pairing_request(const uint8_t *features)
{
    SmpState *state = &controller.smp;
    memcpy(&state->peer, features, sizeof state->peer);
    state->temporary_key_set = 0;
    bt_reverse(controller.peer_address, state->address, sizeof state->address);
    memset(state->local_random, 0, sizeof state->local_random);
    state->local = pairing_features.response.features;
    state->request = (PairingPacket){PAIRING_REQUEST, state->peer};
    state->response = pairing_features.response;
    memset(state->temporary_key, 0, sizeof state->temporary_key);
    smp_confirm(state->local_random, controller.peer_address_type, state->local_confirm);
    send_security(&pairing_features, sizeof pairing_features, NULL);
}

static void pairing_random(const uint8_t *random)
{
    SmpState *state = &controller.smp;
    memcpy(state->peer_random, random, sizeof state->peer_random);
    /* Bluetooth legacy s1 uses the low eight octets of each random. */
    memcpy(controller.local_key, state->peer_random, 8);
    memcpy(controller.local_key + 8, state->local_random, 8);
    smp_encrypt(controller.local_key, controller.local_key);
    uint8_t confirm[16];
    smp_confirm(state->peer_random, controller.peer_address_type, confirm);
    send_security(smp_random_reply, sizeof smp_random_reply, state->local_random);
}

static void save_identity(const uint8_t *address)
{
    PeerHistory history;
    memcpy(controller.remote_address, address, sizeof controller.remote_address);
    records_read(RECORD_LE_PEERS, &history, sizeof history);
    memcpy(controller.le_peers, history.peers, sizeof history.peers);
    uint8_t slot = 0;
    /* SI compares the supplied address with slot zero only. */
    if (history.signature == 0x55 &&
        memcmp(controller.remote_address, controller.le_peers[0].address,
               sizeof controller.remote_address)) {
        slot = history.last + 1;
        if (slot >= LE_PEERS)
            slot = 0;
    }
    controller.le_peer_slot = slot;
    LePeer *peer = &controller.le_peers[slot];
    memcpy(peer->address, controller.remote_address, sizeof peer->address);
    memcpy(peer->peer_key, controller.flashplay.peer_key, sizeof peer->peer_key);
    memcpy(peer->local_key, controller.local_key, sizeof peer->local_key);
    history.signature = 0x55;
    history.last = slot;
    memcpy(history.peers, controller.le_peers, sizeof history.peers);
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
            memcpy(controller.flashplay.peer_key, value, sizeof controller.flashplay.peer_key);
            controller.profile_dirty = 1;
            break;
        case IDENTITY_ADDRESS_INFORMATION:
            save_identity(value + 1);
            break;
    }
}
