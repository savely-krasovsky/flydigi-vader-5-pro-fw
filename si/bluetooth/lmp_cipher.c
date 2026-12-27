#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_encryption.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/transport.h"

enum {
    ACCEPTED = 6,
    ENCRYPTION_REFRESH = 48,
};

static const char pause_fields[] = "G11";
const char lmp_start_fields[] = "e1C016";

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

void lmp_receive_start(LmpConnection *connection, uint8_t *random)
{
    lmp_set_frame_key(connection, random);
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

inline void lmp_stop_accepted(LmpConnection *connection)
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
        lmp_response(connection, lmp_start_fields, 2, LMP_START_ENCRYPTION, random);
        lmp_set_frame_key(connection, random);
    }
}
