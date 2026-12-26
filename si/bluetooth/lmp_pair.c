#include "bluetooth/lmp_pair.h"
#include "reconstruction/literals.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/bytes.h"
#include "bluetooth/commands.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_receive.h"
#include "sdk/ssp.h"
#include "system/fault.h"
#include <string.h>

enum {
    DISPLAY_ONLY = 0,
    DISPLAY_YES_NO = 1,
    KEYBOARD_ONLY = 2,
    NO_INPUT_OUTPUT = 3,
    MITM_REQUIRED = 1,
    PUBLIC_KEY_FRAGMENT = 16,
};

static void failed(void)
{
    cpu_assert_debug();
    for (;;) {
    }
}

void lmp_select_protocol(struct PairingState *pairing)
{
    if (!pairing)
        failed();
    if (!((pairing->local_authentication | pairing->remote_authentication) & MITM_REQUIRED)) {
        pairing->protocol = PAIR_CONFIRM;
        pairing->passkey_bit = 0;
        return;
    }

    pairing->protocol = UINT8_MAX;
    uint8_t local = pairing->local_capability;
    uint8_t remote = pairing->remote_capability;
    if ((local <= DISPLAY_YES_NO && remote <= DISPLAY_YES_NO) || local == NO_INPUT_OUTPUT ||
        remote == NO_INPUT_OUTPUT) {
        pairing->protocol = PAIR_CONFIRM;
        pairing->passkey_bit = 0;
    } else if (local == KEYBOARD_ONLY || remote == KEYBOARD_ONLY) {
        pairing->protocol = PAIR_PASSKEY;
    } else if (pairing->remote_oob && pairing->local_oob) {
        pairing->protocol = PAIR_OOB;
    } else {
        failed();
    }
}

void lmp_prepare_public_key(LmpConnection *connection)
{
    struct PairingState *pairing = connection->pairing;
    pairing->major_type = 1;
    pairing->minor_type = 1;
    pairing->length = sizeof pairing->local_key;
    radio_block_rx(connection->link);
    ssp_public_key(connection->pairing->local_key);

    /* LMP transmits X and Y as separate little-endian coordinates. */
    unsigned half = connection->pairing->length / 2;
    endian_change(connection->pairing->local_key, half);
    endian_change(connection->pairing->local_key + half, half);
    connection->pairing->local_key_size = 0;
    radio_resume_rx(connection->link);
}

void lmp_receive_public_key(LmpConnection *connection, const uint8_t *payload)
{
    memcpy(connection->pairing->remote_key + connection->pairing->remote_key_size, payload,
           PUBLIC_KEY_FRAGMENT);
    connection->pairing->remote_key_size += PUBLIC_KEY_FRAGMENT;
    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_ENCAPSULATED_PAYLOAD >> 1);
    if (connection->pairing->remote_key_size != connection->pairing->length)
        return;

    uint8_t key[connection->pairing->length];
    unsigned half = connection->pairing->length / 2;
    bt_reverse(connection->pairing->remote_key, key, half);
    bt_reverse(connection->pairing->remote_key + half, key + half, half);
    if (!ssp_shared_secret(key, connection->pairing->shared_key))
        failed();
    endian_change(connection->pairing->shared_key, sizeof connection->pairing->shared_key);
}
