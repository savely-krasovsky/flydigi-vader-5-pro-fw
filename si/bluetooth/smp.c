#include "bluetooth/smp.h"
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
    SMP_CID = 6,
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
    uint8_t handle[2], acl_size[2], size[2], channel[2], code, value[16];
} SecurityPacket;

_Static_assert(sizeof(SecurityPacket) == 25 && offsetof(SecurityPacket, value) == 9,
               "ACL security packet");

static void send_security(unsigned code, const void *data, unsigned length)
{
    uint16_t handle = controller.le_handle;
    SecurityPacket packet = {.handle = {handle, handle >> 8},
                             .acl_size = {length + 5},
                             .size = {length + 1},
                             .channel = {SMP_CID},
                             .code = code};
    memcpy(packet.value, data, length);
    controller_route_acl((const uint8_t *)&packet, offsetof(SecurityPacket, value) + length);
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
    send_security(ENCRYPTION_INFORMATION, controller.local_key, 16);
    task_delay(1);
    uint8_t identification[10] = {0};
    memcpy(identification + 2, controller.local_key, 8);
    send_security(CENTRAL_IDENTIFICATION, identification, sizeof identification);
    task_delay(1);
    send_security(IDENTITY_INFORMATION, controller.local_key, 16);
    task_delay(1);
    uint8_t identity[7] = {0};
    memcpy(identity + 1, controller.le_address, sizeof controller.le_address);
    send_security(IDENTITY_ADDRESS_INFORMATION, identity, sizeof identity);
    task_delay(1);
}

static void pairing_request(const uint8_t *features)
{
    SmpState *state = &controller.smp;
    memcpy(&state->peer, features, sizeof state->peer);
    state->temporary_key_set = 0;
    bt_reverse(controller.peer_address, state->address, sizeof state->address);
    memset(state->local_random, 0, sizeof state->local_random);
    state->local = (PairingFeatures){
        .io = 3, .authentication = 1, .key_size = 16, .initiator_keys = 3, .responder_keys = 3};
    state->request = (PairingPacket){PAIRING_REQUEST, state->peer};
    state->response = (PairingPacket){PAIRING_RESPONSE, state->local};
    memset(state->temporary_key, 0, sizeof state->temporary_key);
    smp_confirm(state->local_random, controller.peer_address_type, state->local_confirm);
    send_security(PAIRING_RESPONSE, &state->local, sizeof state->local);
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
    send_security(PAIRING_RANDOM, state->local_random, sizeof state->local_random);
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
            send_security(PAIRING_CONFIRM, state->local_confirm, sizeof state->local_confirm);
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
