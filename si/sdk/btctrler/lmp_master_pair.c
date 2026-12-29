#include "sdk/btctrler/lmp_master_pair.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_pair.h"
#include "sdk/btctrler/lmp_pair_role.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"

static void send_capability(LmpConnection *connection, const LmpRequest *request)
{
    struct PairingState *pair = lmp_malloc(sizeof *pair);
    connection->pairing = pair;
    if (!pair)
        cpu_assert_debug();
    pair->local_capability = request->io.capability;
    pair->local_oob = request->io.oob;
    pair->local_authentication = request->io.authentication;
    lmp_request(connection, "b05", LMP_ESCAPE_EXTENDED, LMP_EXT_IO_REQUEST, pair->local_capability,
                pair->local_oob, pair->local_authentication);
    lmp_prepare_public_key(connection);
}

/* The steps up to the public keys. Returns false for any other step. */
static bool exchange_keys(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                          const ReceivePacket *packet, const uint32_t *command)
{
    switch (connection->step) {
        case SEND_IO_CAPABILITY:
            lmp_emit_event(HCI_EVENT_IO_CAPABILITY_REQUEST, address_fields,
                           connection->link->address);
            connection->step = WAIT_IO_CAPABILITY_REPLY;
            return true;
        case WAIT_IO_CAPABILITY_REPLY:
            if (*command == HCI_IO_CAPABILITY_REPLY) {
                send_capability(connection, lmp_host_request(command));
                connection->step = WAIT_IO_CAPABILITY;
            }
            return true;
        case WAIT_IO_CAPABILITY:
            if (extended == LMP_EXT_IO_RESPONSE) {
                lmp_receive_capability(connection, packet->data + 2);
                connection->step = lmp_send_key_header(connection);
            }
            return true;
        case WAIT_HEADER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_HEADER)
                connection->step = lmp_send_first_fragment(connection);
            return true;
        case WAIT_PAYLOAD_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_PAYLOAD &&
                lmp_send_next_fragment(connection))
                connection->step = WAIT_KEY_HEADER;
            return true;
        case WAIT_KEY_HEADER:
            if (opcode == LMP_ENCAPSULATED_HEADER)
                connection->step = lmp_accept_key_header(connection);
            return true;
        case WAIT_KEY_PAYLOAD:
            if (opcode == LMP_ENCAPSULATED_PAYLOAD &&
                connection->pairing->remote_key_size == connection->pairing->length &&
                connection->pairing->protocol == PAIR_CONFIRM)
                connection->step = WAIT_PAIRING_CONFIRM;
            return true;
        default:
            return false;
    }
}

static void send_number(LmpConnection *connection)
{
    uint8_t protocol = connection->pairing->protocol;
    if (protocol == PAIR_CONFIRM)
        lmp_random(connection->pairing->local_random);
    if (protocol == PAIR_CONFIRM || protocol == PAIR_PASSKEY)
        lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_NUMBER,
                     connection->pairing->local_random);
}

static void number_received(LmpConnection *connection)
{
    switch (lmp_verify_number(connection)) {
        case PAIR_CHECK:
            connection->step = WAIT_DHKEY_ACCEPTED;
            break;
        case PAIR_NEXT_ROUND:
            connection->step = WAIT_PAIRING_CONFIRM;
            break;
        case PAIR_ASK_USER:
            connection->step = WAIT_USER_CONFIRMATION;
            break;
        case PAIR_REJECT:
        default:
            break;
    }
}

static void user_answered(LmpConnection *connection, uint32_t command)
{
    if (command == HCI_USER_CONFIRMATION_REPLY) {
        connection->pairing->local_confirm = CONFIRMED;
        lmp_request_check(connection);
        connection->step = WAIT_DHKEY_ACCEPTED;
    } else if (command == HCI_USER_CONFIRMATION_NEGATIVE_REPLY) {
        connection->pairing->local_confirm = DECLINED;
        lmp_reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
        lmp_detach(connection, HCI_AUTHENTICATION_FAILURE);
    }
}

/* Returns true if the peer has proved that it holds the same key. */
static bool check_received(LmpConnection *connection, const uint8_t *check)
{
    if (!lmp_verify_check(connection, check)) {
        lmp_reject_pairing(connection, LMP_DHKEY_CHECK);
        return false;
    }
    lmp_accept(connection, LMP_DHKEY_CHECK);
    lmp_pairing_complete(connection, 0);
    lmp_derive_link_key(connection);
    connection->step = SEND_CHALLENGE;
    connection->stage = LMP_LOCAL_KEY;
    lmp_finish_pairing(connection);
    return true;
}

int lmp_master_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    const ReceivePacket *packet, const uint32_t *command)
{
    if (exchange_keys(connection, opcode, extended, packet, command))
        return 0;
    switch (connection->step) {
        case WAIT_PAIRING_CONFIRM:
            if (opcode == LMP_SIMPLE_PAIRING_CONFIRM) {
                send_number(connection);
                connection->step = WAIT_NUMBER_ACCEPTED;
            }
            break;
        case WAIT_NUMBER_ACCEPTED:
            if (extended == LMP_SIMPLE_PAIRING_NUMBER)
                connection->step = WAIT_PAIRING_NUMBER;
            break;
        case WAIT_PAIRING_NUMBER:
            if (opcode == LMP_SIMPLE_PAIRING_NUMBER)
                number_received(connection);
            break;
        case WAIT_USER_CONFIRMATION:
            user_answered(connection, *command);
            break;
        case WAIT_DHKEY_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_DHKEY_CHECK)
                connection->step = WAIT_DHKEY_CHECK;
            break;
        case WAIT_DHKEY_CHECK:
            if (opcode == LMP_DHKEY_CHECK)
                return check_received(connection, packet->data + 1);
            break;
        default:
            break;
    }
    return 0;
}
