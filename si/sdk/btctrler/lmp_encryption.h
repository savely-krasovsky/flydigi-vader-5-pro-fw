#ifndef SI_LMP_ENCRYPTION_H
#define SI_LMP_ENCRYPTION_H

#include "sdk/btctrler/exchange.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_role.h"
#include "sdk/btctrler/lmp_slave.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/classic.h"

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
    lmp_encryption_enabled(connection->handle);
    uint8_t role = connection->role;
    connection->step = LMP_IDLE;
    connection->stage = LMP_CONNECTED;
    if (change_handler && role)
        lmp_set_handler(connection, lmp_slave);
    RoleSwitch *change = connection->role_switch;
    if (change && change->changed) {
        change->changed = 0;
        if (change->state == SWITCH_SUCCEEDED)
            lmp_role_changed(connection->role, connection->link, 0);
        else
            lmp_role_changed(connection->role, connection->link, HCI_ROLE_SWITCH_FAILED);
        lmp_role_close(connection);
    }
}

static inline void lmp_slave_encryption_enabled(LmpConnection *connection)
{
    connection->step = LMP_IDLE;
    connection->stage = LMP_CONNECTED;
    lmp_encryption_enabled(connection->handle);
}

void lmp_start_encryption(LmpConnection *connection);
int lmp_master_encrypt(LmpConnection *connection, enum LmpOpcode opcode, unsigned extended,
                       const uint32_t *command);

#endif
