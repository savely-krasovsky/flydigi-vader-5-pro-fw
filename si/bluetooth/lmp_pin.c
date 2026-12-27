#include "bluetooth/lmp_legacy.h"
#include "reconstruction/catalog.h"
#include "bluetooth/lmp_authentication.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/transport.h"
#include "sdk/classic.h"
#include "system/fault.h"
#include <string.h>

enum {
    USE_LINK_KEY = 1,
    KEY_MISSING = 6,
    PIN_REQUEST = 22,
    HCI_PIN_REPLY = 0x040d,
    HCI_PIN_REJECT = 0x040e,
    REMOTE_USER_TERMINATED = 0x13,
};

static inline void pin_reply(LmpConnection *connection, const LmpRequest *request, uint8_t *random)
{
    connection->cipher = lmp_malloc(sizeof *connection->cipher);
    if (!connection->cipher) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    unsigned length = request->pin.length;
    lmp_random(random);
    lmp_request(connection, catalog.lmp_block_fields, LMP_IN_RAND, random);
    function_E22(request->pin.data, random, length, connection->link->address,
                 connection->cipher->initial);
    connection->step = WAIT_INITIAL_ACCEPTED;
}

static inline void send_combination(LmpConnection *connection, uint8_t *random)
{
    if (connection->encryption & USE_LINK_KEY)
        memcpy(connection->cipher->initial, connection->link_key,
               sizeof connection->cipher->initial);
    lmp_random(random);
    function_E21(hci_info.address, random, connection->cipher->combination);
    lmp_combine(random, connection->cipher->initial, connection->cipher->peer);
    lmp_request(connection, catalog.lmp_block_fields, LMP_COMB_KEY, connection->cipher->peer);
    connection->step = WAIT_COMBINATION;
}

void lmp_master_pin(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command)
{
    uint8_t random[16], peer_part[16], peer_random[16];
    LinkResponse result;
    switch (connection->step) {
        case REQUEST_PIN:
            lmp_emit_event(PIN_REQUEST, catalog.address_fields, connection->link->address);
            connection->step = WAIT_PIN_REPLY;
            break;
        case WAIT_PIN_REPLY:
            if (*command == HCI_PIN_REPLY)
                pin_reply(connection, lmp_host_request(command), random);
            else if (*command == HCI_PIN_REJECT)
                lmp_detach(connection, KEY_MISSING);
            break;
        case WAIT_INITIAL_ACCEPTED:
            if (extended != LMP_IN_RAND)
                break;
            if (opcode == LMP_REJECTED) {
                lmp_detach(connection, REMOTE_USER_TERMINATED);
                break;
            }
            /* fall through */
        case SEND_COMBINATION:
            send_combination(connection, random);
            break;
        case WAIT_COMBINATION:
            if (opcode != LMP_COMB_KEY)
                break;
            lmp_random(connection->cipher->random);
            lmp_request(connection, catalog.lmp_block_fields, LMP_AU_RAND,
                        connection->cipher->random);
            lmp_combine(packet->data + 1, connection->cipher->initial, peer_random);
            function_E21(connection->link->address, peer_random, peer_part);
            lmp_combine(connection->cipher->combination, peer_part, connection->link_key);
            function_E1(connection->link->address, connection->cipher->random, connection->link_key,
                        (uint8_t *)&result);
            lmp_store_response(connection, &result);
            connection->step = WAIT_RESPONSE;
            break;
        case WAIT_RESPONSE:
            if (opcode == LMP_SRES && connection->cipher->match != RESPONSE_INCORRECT)
                connection->step = WAIT_CHALLENGE;
            break;
        case WAIT_CHALLENGE:
            if (opcode != LMP_AU_RAND)
                break;
            lmp_authenticated(connection);
            connection->step = WAIT_MODE_REQUEST;
            connection->stage = LMP_LOCAL_ENCRYPTION;
            lmp_key_notification(connection);
            lmp_cipher_close(connection);
            break;
    }
}
