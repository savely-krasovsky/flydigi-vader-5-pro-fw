#include "sdk/btctrler/lmp_pair_role.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/transport.h"
#include "sdk/ssp.h"

/* A public key travels in blocks of this many bytes. */
enum { KEY_FRAGMENT = 16 };

enum LmpStep lmp_send_key_header(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    lmp_response(connection, "1111", LMP_ENCAPSULATED_HEADER, pair->major_type, pair->minor_type,
                 pair->length);
    return WAIT_HEADER_ACCEPTED;
}

enum LmpStep lmp_accept_key_header(LmpConnection *connection)
{
    lmp_accept(connection, LMP_ENCAPSULATED_HEADER);
    return WAIT_KEY_PAYLOAD;
}

enum LmpStep lmp_send_first_fragment(LmpConnection *connection)
{
    lmp_response(connection, lmp_block_fields, LMP_ENCAPSULATED_PAYLOAD,
                 connection->pairing->local_key);
    connection->pairing->local_key_size = KEY_FRAGMENT;
    return WAIT_PAYLOAD_ACCEPTED;
}

bool lmp_send_next_fragment(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    lmp_response(connection, lmp_block_fields, LMP_ENCAPSULATED_PAYLOAD,
                 pair->local_key + pair->local_key_size);
    pair = connection->pairing;
    pair->local_key_size += KEY_FRAGMENT;
    return pair->local_key_size == pair->length;
}

void lmp_derive_link_key(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    uint8_t *peer = connection->link->address;
    if (connection->role)
        f2_function(pair->shared_key, pair->remote_random, pair->local_random, peer,
                    hci_info.address, connection->link_key);
    else
        f2_function(pair->shared_key, pair->local_random, pair->remote_random, hci_info.address,
                    peer, connection->link_key);
}

void lmp_finish_pairing(LmpConnection *connection)
{
    connection->encryption_status |= NOTIFY_KEY;
    lmp_free(connection->pairing);
    connection->pairing = NULL;
}

void lmp_pairing_complete(LmpConnection *connection, int status)
{
    lmp_emit_event(HCI_EVENT_PAIRING_COMPLETE, "1A", status, connection->link->address);
}

void lmp_reject_pairing(LmpConnection *connection, enum LmpOpcode opcode)
{
    lmp_reject(connection, opcode, HCI_AUTHENTICATION_FAILURE);
}
