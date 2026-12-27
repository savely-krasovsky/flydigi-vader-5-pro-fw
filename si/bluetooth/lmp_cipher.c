#include "bluetooth/lmp_cipher.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/transport.h"
#include "driver/random.h"
#include "sdk/classic.h"

enum {
    ACCEPTED = 6,
    START_ENCRYPTION = 34,
    ENCRYPTION_REFRESH = 48,
};

static const char pause_fields[] = "G11";
static const char start_fields[] = "e1C016";

void lmp_random(uint8_t output[16])
{
    random_fill_words(output, 16);
}

void lmp_receive_mode(LmpConnection *connection)
{
    lmp_cancel_encryption_timer(connection);
    connection->encryption_status |= MODE_REQUESTED;
    lmp_response(connection, literals.opcode_reason, ACCEPTED, 15);
}

void lmp_receive_size(LmpConnection *connection, uint8_t size)
{
    connection->key_size = size;
    lmp_response(connection, literals.opcode_reason, ACCEPTED, 16);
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
    lmp_response(connection, literals.opcode_reason, ACCEPTED, 17);
    connection->encryption_status = ENCRYPTED;
}

void lmp_start_accepted(LmpConnection *connection)
{
    radio_frame_encryption(connection->link->frame, 1, 1);
    connection->link->acl_enabled &= ~ACL_PAUSED;
    if (connection->encryption & ENCRYPTED) {
        lmp_emit_event(ENCRYPTION_REFRESH, literals.byte_handle_fields, 0, connection->handle);
    } else {
        connection->encryption_status = ENCRYPTED;
    }
}

void lmp_stop_accepted(LmpConnection *connection)
{
    connection->encryption_status |= RESUME_PENDING;
    connection->link->acl_enabled |= ACL_PAUSED;
    radio_frame_encryption(connection->link->frame, 0, 0);
}

void lmp_receive_stop(LmpConnection *connection)
{
    lmp_stop_accepted(connection);
    lmp_response(connection, literals.opcode_reason, ACCEPTED, 18);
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
    if (connection->encryption_status & RESUME_PENDING) {
        connection->encryption_status &= ~RESUME_PENDING;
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
