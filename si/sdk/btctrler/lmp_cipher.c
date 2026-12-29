#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_authentication.h"
#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/lmp_encryption_timer.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/transport.h"
#include "driver/random.h"

static const char pause_fields[] = "G11";
const char lmp_start_fields[] = "e1C016";

void lmp_receive_mode(LmpConnection *connection)
{
    lmp_cancel_encryption_timer(connection);
    connection->encryption_status |= MODE_REQUESTED;
    lmp_accept(connection, LMP_ENCRYPTION_MODE_REQUEST);
}

void lmp_receive_size(LmpConnection *connection, uint8_t size)
{
    connection->key_size = size;
    lmp_accept(connection, LMP_KEY_SIZE_REQUEST);
}

void lmp_receive_start(LmpConnection *connection, uint8_t *random)
{
    lmp_set_frame_key(connection, random);
    radio_frame_encryption(connection->link->frame, 1, 1);
    connection->link->acl_enabled &= ~ACL_PAUSED;
    lmp_accept(connection, LMP_START_ENCRYPTION);
    connection->encryption_status = ENCRYPTED;
}

void lmp_start_accepted(LmpConnection *connection)
{
    radio_frame_encryption(connection->link->frame, 1, 1);
    connection->link->acl_enabled &= ~ACL_PAUSED;
    if (connection->encryption & ENCRYPTED) {
        lmp_emit_event(HCI_EVENT_KEY_REFRESH, "1H", 0, connection->handle);
    } else {
        connection->encryption_status = ENCRYPTED;
    }
}

inline void lmp_stop_accepted(LmpConnection *connection)
{
    connection->encryption_status |= RESUME_PENDING;
    connection->link->acl_enabled |= ACL_PAUSED;
    radio_frame_encryption(connection->link->frame, 0, 0);
}

void lmp_receive_stop(LmpConnection *connection)
{
    lmp_stop_accepted(connection);
    lmp_accept(connection, LMP_STOP_ENCRYPTION);
}

void lmp_receive_pause(LmpConnection *connection)
{
    if (connection->role)
        lmp_response(connection, pause_fields, LMP_ESCAPE_EXTENDED, LMP_EXT_PAUSE_ENCRYPTION);
    else
        connection->step = SEND_STOP_ENCRYPTION;
}

void lmp_receive_resume(LmpConnection *connection)
{
    if (connection->encryption_status & RESUME_PENDING) {
        connection->encryption_status &= ~RESUME_PENDING;
        uint8_t random[16];
        lmp_random(random);
        lmp_response(connection, lmp_start_fields, ENCRYPT_RX, LMP_START_ENCRYPTION, random);
        lmp_set_frame_key(connection, random);
    }
}

static const char response_fields[] = "1C004";

void lmp_initial_random(LmpConnection *connection, const uint8_t *random)
{
    lmp_cipher_open(connection);
    memcpy(connection->cipher->random, random, 16);
}

void lmp_cipher_open(LmpConnection *connection)
{
    lmp_prepare_cipher(connection);
}

void lmp_respond_to_challenge(LmpConnection *connection, uint8_t *random)
{
    lmp_cancel_encryption_timer(connection);
    connection->encryption_timer =
        timer_once(connection, lmp_encryption_timeout, AUTHENTICATION_TIMEOUT_MS);
    lmp_authenticate(connection, hci_info.address, random);
    lmp_response(connection, response_fields, LMP_SRES, connection->cipher->response);
}

void lmp_receive_challenge(LmpConnection *connection, const uint8_t *random)
{
    lmp_initial_random(connection, random);
    connection->encryption_status |= CHALLENGE_RECEIVED;
    if (connection->stage || connection->step != WAIT_AUTHENTICATION)
        lmp_respond_to_challenge(connection, connection->cipher->random);
}

static const char io_fields[] = "A111";

void lmp_receive_capability(LmpConnection *connection, const uint8_t *io)
{
    struct PairingState *pair = connection->pairing;
    pair->remote_capability = io[0];
    pair->remote_oob = io[1];
    pair->remote_authentication = io[2];
    pair->remote_key_size = 0;
    pair->protocol = 0;
    pair->passkey_bit = 0;
    lmp_emit_event(HCI_EVENT_IO_CAPABILITY_RESPONSE, io_fields, connection->link->address,
                   pair->remote_capability, pair->remote_oob, pair->remote_authentication);
}

void lmp_random(uint8_t output[16])
{
    random_fill_words(output, 16);
}
