#include "sdk/btctrler/lmp_pair.h"
#include "sdk/btctrler/acl_receive.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include "sdk/ssp.h"
#include <string.h>

enum {
    DISPLAY_ONLY = 0,
    DISPLAY_YES_NO = 1,
    KEYBOARD_ONLY = 2,
    NO_INPUT_OUTPUT = 3,
    MITM_REQUIRED = 1,
    PUBLIC_KEY_FRAGMENT = 16,
};

/* The type of the encapsulated PDU that carries a P-192 public key. */
enum { ENCAPSULATED_KEY_MAJOR = 1, ENCAPSULATED_KEY_P192 = 1 };

void lmp_select_protocol(struct PairingState *pairing)
{
    if (!pairing)
        cpu_assert_debug();
    if (!(pairing->local_authentication & MITM_REQUIRED) &&
        !(pairing->remote_authentication & MITM_REQUIRED)) {
        pairing->protocol = PAIR_CONFIRM;
        pairing->passkey_bit = 0;
        return;
    }

    pairing->protocol = UINT8_MAX;
    uint8_t local = pairing->local_capability;
    if ((local <= DISPLAY_YES_NO && pairing->remote_capability <= DISPLAY_YES_NO) ||
        local == NO_INPUT_OUTPUT || pairing->remote_capability == NO_INPUT_OUTPUT) {
        pairing->protocol = PAIR_CONFIRM;
        pairing->passkey_bit = 0;
    } else if (local == KEYBOARD_ONLY || pairing->remote_capability == KEYBOARD_ONLY) {
        pairing->protocol = PAIR_PASSKEY;
    } else if (pairing->remote_oob && pairing->local_oob) {
        pairing->protocol = PAIR_OOB;
    } else {
        cpu_assert_debug();
    }
}

void lmp_prepare_public_key(LmpConnection *connection)
{
    struct PairingState *pairing = connection->pairing;
    pairing->major_type = ENCAPSULATED_KEY_MAJOR;
    pairing->minor_type = ENCAPSULATED_KEY_P192;
    pairing->length = sizeof pairing->local_key;
    radio_block_rx(connection->link);
    ssp_public_key(connection->pairing->local_key);

    /* LMP transmits X and Y as separate little-endian coordinates. */
    endian_change(connection->pairing->local_key, connection->pairing->length / 2);
    unsigned half = connection->pairing->length / 2;
    endian_change(connection->pairing->local_key + half, half);
    connection->pairing->local_key_size = 0;
    radio_resume_rx(connection->link);
}

void lmp_receive_public_key(LmpConnection *connection, const uint8_t *payload)
{
    memcpy(connection->pairing->remote_key + connection->pairing->remote_key_size, payload,
           PUBLIC_KEY_FRAGMENT);
    connection->pairing->remote_key_size += PUBLIC_KEY_FRAGMENT;
    lmp_accept(connection, LMP_ENCAPSULATED_PAYLOAD);
    if (connection->pairing->remote_key_size != connection->pairing->length)
        return;

    uint8_t key[connection->pairing->length];
    bt_reverse(connection->pairing->remote_key, key, connection->pairing->length / 2);
    int half = connection->pairing->length / 2;
    bt_reverse(connection->pairing->remote_key + half, key + half, half);
    if (!ssp_shared_secret(key, connection->pairing->shared_key))
        cpu_assert_debug();
    endian_change(connection->pairing->shared_key, sizeof connection->pairing->shared_key);
}

void lmp_local_check(LmpConnection *connection, uint8_t output[16])
{
    uint8_t io[3];
    uint8_t random[16] = {0};
    struct PairingState *pair = connection->pairing;
    io[0] = pair->local_capability;
    io[1] = pair->local_oob;
    io[2] = pair->local_authentication;
    if (pair->protocol == PAIR_PASSKEY)
        memcpy(random, &pair->passkey, sizeof pair->passkey);
    pair = connection->pairing;
    f3_function(pair->shared_key, pair->local_random, pair->remote_random, random, io,
                hci_info.address, connection->link->address, output);
}

void lmp_accept_check(LmpConnection *connection)
{
    uint8_t check[16];
    lmp_local_check(connection, check);
    lmp_accept(connection, LMP_DHKEY_CHECK);
    lmp_response(connection, lmp_block_fields, LMP_DHKEY_CHECK, check);
}

bool lmp_verify_check(LmpConnection *connection, const uint8_t *payload)
{
    uint8_t received[16], random[16] = {0};
    memcpy(received, payload, sizeof received);
    struct PairingState *pair = connection->pairing;
    uint8_t io[] = {pair->remote_capability, pair->remote_oob, pair->remote_authentication};
    if (pair->protocol == PAIR_PASSKEY)
        memcpy(random, &pair->passkey, sizeof pair->passkey);
    uint8_t expected[16];
    pair = connection->pairing;
    f3_function(pair->shared_key, pair->remote_random, pair->local_random, random, io,
                connection->link->address, hci_info.address, expected);
    connection->encryption_status |= MUTUAL_AUTHENTICATION;
    return memcmp(received, expected, sizeof received) == 0;
}

void lmp_request_check(LmpConnection *connection)
{
    uint8_t check[16];
    lmp_local_check(connection, check);
    lmp_request(connection, lmp_block_fields, LMP_DHKEY_CHECK, check);
}

enum PairingAction lmp_verify_number(LmpConnection *connection)
{
    uint8_t confirm_bit, expected[16];
    struct PairingState *pair = connection->pairing;
    if (pair->protocol == PAIR_PASSKEY) {
        confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
        ++pair->passkey_bit;
    } else {
        confirm_bit = 0;
    }
    f1_function(pair->remote_key, pair->local_key, pair->remote_random, &confirm_bit, expected);
    if (memcmp(expected, connection->pairing->remote_commitment, sizeof expected) != 0) {
        lmp_reject(connection, LMP_SIMPLE_PAIRING_NUMBER, HCI_AUTHENTICATION_FAILURE);
        return PAIR_REJECT;
    }

    lmp_accept(connection, LMP_SIMPLE_PAIRING_NUMBER);
    pair = connection->pairing;
    if (pair->protocol != PAIR_PASSKEY) {
        uint32_t number =
            g_function(pair->local_key, pair->remote_key, pair->local_random, pair->remote_random);
        lmp_emit_event(HCI_EVENT_USER_CONFIRMATION_REQUEST, "A4", connection->link->address,
                       number);
        return PAIR_ASK_USER;
    }

    if (pair->passkey_bit >= PASSKEY_ROUNDS) {
        pair->passkey_bit = 0;
        lmp_request_check(connection);
        return PAIR_CHECK;
    }
    confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
    lmp_random(pair->local_random);
    pair = connection->pairing;
    f1_function(pair->local_key, pair->remote_key, pair->local_random, &confirm_bit,
                pair->local_commitment);
    lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                 connection->pairing->local_commitment);
    return PAIR_NEXT_ROUND;
}
