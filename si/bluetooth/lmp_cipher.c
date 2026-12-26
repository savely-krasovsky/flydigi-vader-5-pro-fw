#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include "sdk/classic.h"
#include "system/fault.h"
#include "system/task_timer.h"
#include <string.h>

enum {
    ACCEPTED = 6,
    SRES = 24,
    START_ENCRYPTION = 34,
    ENCRYPTION_REFRESH = 48,
    AUTHENTICATION_FAILURE = 5,
    TRANSACTION_COLLISION = 35,
    MODE_DELAY_MS = 200,
    CHALLENGE_RECEIVED = 128,
    RESUME_PENDING = 16,
};

static const char pause_fields[] = "G11";
static const char start_fields[] = "e1C016";
static const char response_fields[] = "1C004";

void lmp_random_bytes(uint8_t *output, uint8_t size)
{
    while (size) {
        uint32_t word = RANDOM_NUMBER;
        uint8_t n = size >= sizeof word ? sizeof word : size;
        memcpy(output, &word, n);
        delay(10);
        output += n;
        size -= n;
    }
}

void lmp_random(uint8_t output[16])
{
    lmp_random_bytes(output, 16);
}

void lmp_cipher_open(LmpConnection *connection)
{
    if (connection->cipher)
        return;
    connection->cipher = lmp_malloc(sizeof *connection->cipher);
    if (!connection->cipher) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

void lmp_initial_random(LmpConnection *connection, const uint8_t *random)
{
    lmp_cipher_open(connection);
    memcpy(connection->cipher->random, random, 16);
}

static void authenticate(LmpConnection *connection, uint8_t *address, uint8_t *random)
{
    LinkResponse result;
    classic_authenticate(address, random, connection->link_key, &result);
    memcpy(connection->cipher->response, result.response, sizeof result.response);
    memcpy(connection->cipher_offset, result.offset, sizeof result.offset);
}

void lmp_respond_to_challenge(LmpConnection *connection, uint8_t *random)
{
    lmp_cancel_encryption_timer(connection);
    connection->encryption_timer = timer_once(connection, lmp_encryption_timeout, MODE_DELAY_MS);
    authenticate(connection, hci_info.address, random);
    lmp_response(connection, response_fields, SRES, connection->cipher->response);
}

void lmp_receive_challenge(LmpConnection *connection, const uint8_t *random)
{
    lmp_initial_random(connection, random);
    connection->encryption |= CHALLENGE_RECEIVED;
    if (connection->stage || connection->step != WAIT_AUTHENTICATION)
        lmp_respond_to_challenge(connection, connection->cipher->random);
}

void lmp_expect_response(LmpConnection *connection)
{
    authenticate(connection, connection->link->address, connection->cipher->random);
}

void lmp_receive_response(LmpConnection *connection, const uint8_t *response)
{
    lmp_expect_response(connection);
    lmp_cancel_encryption_timer(connection);
    if (memcmp(connection->cipher->response, response, 4)) {
        connection->cipher->match = RESPONSE_INCORRECT;
        connection->error = AUTHENTICATION_FAILURE;
        lmp_authentication_complete(connection->handle, AUTHENTICATION_FAILURE);
    } else {
        connection->encryption_timer =
            timer_once(connection, lmp_encryption_timeout, MODE_DELAY_MS);
        connection->cipher->match = RESPONSE_CORRECT;
    }
}

void lmp_challenge_rejected(LmpConnection *connection, uint8_t reason)
{
    if (reason == TRANSACTION_COLLISION) {
        connection->cipher->match = RESPONSE_CORRECT;
        reason = 0;
    }
    lmp_authentication_complete(connection->handle, reason);
}

void lmp_receive_mode(LmpConnection *connection)
{
    lmp_cancel_encryption_timer(connection);
    connection->encryption |= MODE_REQUESTED;
    lmp_response(connection, opcode_reason, ACCEPTED, 15);
}

void lmp_receive_size(LmpConnection *connection, uint8_t size)
{
    connection->key_size = size;
    lmp_response(connection, opcode_reason, ACCEPTED, 16);
}

static void set_key(LmpConnection *connection, uint8_t *random)
{
    uint8_t key[16];
    classic_encryption_key(connection->link_key, random, connection->cipher_offset,
                           connection->key_size, key);
    radio_frame_key(connection->link->frame, key);
}

void lmp_receive_start(LmpConnection *connection, uint8_t *random)
{
    set_key(connection, random);
    radio_frame_encryption(connection->link->frame, 1, 1);
    connection->link->acl_enabled &= ~ACL_PAUSED;
    lmp_response(connection, opcode_reason, ACCEPTED, 17);
    connection->encryption = ENCRYPTED;
    connection->encryption_flags = 0;
}

void lmp_start_accepted(LmpConnection *connection)
{
    radio_frame_encryption(connection->link->frame, 1, 1);
    connection->link->acl_enabled &= ~ACL_PAUSED;
    if (connection->encryption & ENCRYPTED) {
        hci_event(ENCRYPTION_REFRESH, byte_handle_fields, 0, connection->handle);
    } else {
        connection->encryption = ENCRYPTED;
        connection->encryption_flags = 0;
    }
}

void lmp_stop_accepted(LmpConnection *connection)
{
    connection->encryption_flags |= RESUME_PENDING;
    connection->link->acl_enabled |= ACL_PAUSED;
    radio_frame_encryption(connection->link->frame, 0, 0);
}

void lmp_receive_stop(LmpConnection *connection)
{
    lmp_stop_accepted(connection);
    lmp_response(connection, opcode_reason, ACCEPTED, 18);
}

void lmp_receive_pause(LmpConnection *connection)
{
    if (connection->role)
        lmp_response(connection, pause_fields, 254, 23);
    else
        connection->step = SEND_STOP_ENCRYPTION;
}

void lmp_receive_resume(LmpConnection *connection)
{
    if (connection->encryption_flags & RESUME_PENDING) {
        connection->encryption_flags &= ~RESUME_PENDING;
        uint8_t random[16];
        lmp_random(random);
        lmp_response(connection, start_fields, 2, START_ENCRYPTION, random);
        set_key(connection, random);
    }
}

void lmp_start_encryption(LmpConnection *connection)
{
    uint8_t random[16];
    lmp_random(random);
    set_key(connection, random);
    if (connection->encryption & MODE_REQUESTED)
        lmp_response(connection, start_fields, 2, START_ENCRYPTION, random);
    else
        lmp_request(connection, start_fields, 2, START_ENCRYPTION, random);
}
