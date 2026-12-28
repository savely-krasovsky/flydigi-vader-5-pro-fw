#ifndef SI_LMP_ENCRYPTION_H
#define SI_LMP_ENCRYPTION_H

#include "bluetooth/exchange.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_role.h"
#include "bluetooth/lmp_slave.h"
#include "bluetooth/radio_frame.h"
#include "sdk/classic.h"

extern const char lmp_start_fields[];

static inline void lmp_set_frame_key(LmpConnection *connection, uint8_t *random)
{
    uint8_t key[16];
    classic_encryption_key(connection->link_key, random, connection->cipher_offset,
                           connection->key_size, key);
    radio_frame_key(connection->link->frame, key);
}

static inline void lmp_wait_mode(LmpConnection *connection)
{
    connection->step = WAIT_MODE_REQUEST;
    connection->stage = LMP_REMOTE_ENCRYPTION;
}

/* The host sees the role change only after the controller has announced
 * encryption. The slave path publishes its connected state first. */
static inline void lmp_finish_switch(LmpConnection *connection, bool change_handler)
{
    enum { ROLE_SWITCH_FAILED = 53 };
    lmp_encryption_enabled(connection->handle);
    uint8_t role = connection->role;
    connection->step = LMP_IDLE;
    connection->stage = LMP_CONNECTED;
    if (change_handler && role)
        lmp_set_handler(connection, lmp_slave);
    RoleSwitch *change = connection->role_switch;
    if (change && change->changed) {
        change->changed = 0;
        if (change->state == 2)
            lmp_role_changed(connection->role, connection->link, 0);
        else
            lmp_role_changed(connection->role, connection->link, ROLE_SWITCH_FAILED);
        lmp_role_close(connection);
    }
}

static inline void lmp_slave_encryption_enabled(LmpConnection *connection)
{
    connection->step = LMP_IDLE;
    connection->stage = LMP_CONNECTED;
    lmp_encryption_enabled(connection->handle);
}

#endif
