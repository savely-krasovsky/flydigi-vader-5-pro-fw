#include "sdk/btctrler/lmp_master.h"
#include "sdk/btctrler/classic_device.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_master_pair.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_pin.h"
#include "sdk/btctrler/lmp_receive.h"
#include "sdk/btctrler/lmp_role.h"
#include "sdk/btctrler/lmp_slave_key.h"
#include "kernel/fault.h"
#include <string.h>

/* Asks the host for the link key if it wants this connection authenticated. */
static void request_key(LmpConnection *connection)
{
    if (connection->encryption_status & AUTHENTICATE_ON_CONNECT) {
        lmp_key_request(connection->link);
        connection->step = WAIT_LINK_KEY;
    }
}

static void switch_or_request_key(LmpConnection *connection)
{
    if (!connection->switch_role) {
        request_key(connection);
        return;
    }
    connection->switch_role = 0;
    if (!connection->role_switch) {
        lmp_role_request(connection);
        connection->step = WAIT_SWITCH_COMPLETE;
    }
}

static void request_timing(LmpConnection *connection)
{
    if (!(connection->state & TIMING_SENT)) {
        connection->state |= TIMING_SENT;
        lmp_request(connection, "111", LMP_TIMING_REQUEST, classic_device.drift,
                    classic_device.jitter);
    }
    connection->step = WAIT_TIMING;
    connection->accuracy_retries = 2;
}

static void send_max_slots(LmpConnection *connection)
{
    uint8_t supported = connection->features[0];
    RadioLink *link = connection->link;
    uint8_t slots = (supported & FEATURE_5_SLOTS) ? 5 : (supported & FEATURE_3_SLOTS) ? 3 : 1;
    link->max_slots = slots;
    lmp_request(connection, "11", LMP_MAX_SLOTS, slots);
}

/* Returns true once the host has answered. */
static bool link_key_answered(LmpConnection *connection, const uint32_t *command)
{
    if (*command == HCI_LINK_KEY_REPLY) {
        connection->step = SEND_CHALLENGE;
        connection->stage = LMP_LOCAL_KEY;
        memcpy(connection->link_key, lmp_host_request(command)->key, sizeof connection->link_key);
        return true;
    }
    if (*command != HCI_LINK_KEY_NEGATIVE_REPLY)
        return false;
    if (lmp_supports_ssp(connection)) {
        connection->step = SEND_IO_CAPABILITY;
        connection->stage = LMP_LOCAL_SSP;
    } else {
        connection->step = REQUEST_PIN;
        connection->stage = LMP_LOCAL_PIN;
    }
    return true;
}

/* The dispatcher repeats immediately on a transition which needs no new
 * host command or packet. All other steps wait for the next event. */
static bool establish(LmpConnection *connection, uint8_t opcode, uint8_t extended, uint8_t reason,
                      const uint32_t *command)
{
    if (*command == HCI_AUTHENTICATION_REQUESTED)
        connection->encryption_status |= AUTHENTICATE_ON_CONNECT;
    switch (connection->step) {
        case SEND_FEATURES:
            lmp_request_features(connection);
            connection->step = WAIT_FEATURES;
            break;
        case WAIT_FEATURES:
            if (opcode != LMP_FEATURES_RESPONSE)
                break;
            /* fall through */
        case SEND_VERSION:
            lmp_request_version(connection);
            connection->step = WAIT_VERSION;
            break;
        case WAIT_VERSION:
            if (opcode != LMP_VERSION_RESPONSE)
                break;
            if (!(connection->features[7] & FEATURE_EXTENDED)) {
                connection->step = SEND_CONNECTION;
                return true;
            }
            /* fall through */
        case SEND_EXTENDED_FEATURES:
            lmp_request_extended_features(connection);
            connection->step = WAIT_EXTENDED_FEATURES;
            break;
        case WAIT_EXTENDED_FEATURES:
            if (extended != LMP_EXT_FEATURES_RESPONSE)
                break;
            /* fall through */
        case SEND_CONNECTION:
            connection->state |= CONNECTING;
            lmp_request(connection, opcode_only, LMP_HOST_CONNECTION_REQUEST);
            connection->step = WAIT_CONNECTION;
            break;
        case WAIT_CONNECTION:
            if (extended != LMP_HOST_CONNECTION_REQUEST)
                break;
            if (opcode == LMP_REJECTED)
                break;
            connection->state |= CONNECTION_ACCEPTED;
            /* fall through */
        case SEND_PACKET_TABLE:
            lmp_request(connection, "111", LMP_ESCAPE_EXTENDED, LMP_EXT_PACKET_TABLE, 1);
            connection->step = WAIT_PACKET_TABLE;
            break;
        case WAIT_PACKET_TABLE:
            if (reason != LMP_EXT_PACKET_TABLE)
                break;
            /* fall through */
        case SEND_SUPERVISION_TIMEOUT:
        case SEND_TIMING:
            request_timing(connection);
            break;
        case WAIT_TIMING:
            if (opcode != LMP_TIMING_RESPONSE && connection->accuracy_retries) {
                --connection->accuracy_retries;
                break;
            }
            /* fall through */
        case SEND_MAX_SLOTS:
            send_max_slots(connection);
            /* fall through */
        case REQUEST_MAX_SLOTS:
            lmp_request(connection, "11", LMP_MAX_SLOTS_REQUEST, connection->link->max_slots);
            connection->step = WAIT_MAX_SLOTS;
            break;
        case WAIT_MAX_SLOTS:
            if (extended != LMP_MAX_SLOTS_REQUEST)
                break;
            connection->step = REQUEST_LINK_KEY;
            /* fall through */
        case REQUEST_LINK_KEY:
            switch_or_request_key(connection);
            break;
        case WAIT_SWITCH_COMPLETE:
            if (opcode == LMP_REJECTED && extended == LMP_SWITCH_REQUEST)
                request_key(connection);
            break;
        case WAIT_LINK_KEY:
            return link_key_answered(connection, command);
        default:
            break;
    }
    return false;
}

static inline void check_stop(uint8_t opcode)
{
    if (opcode == LMP_REJECTED) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

static void encrypted_switch(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case SEND_START_ENCRYPTION:
            lmp_start_encryption(connection);
            break;
        case WAIT_START_ACCEPTED:
            if (opcode == LMP_REJECTED || extended != LMP_START_ENCRYPTION)
                break;
            lmp_finish_switch(connection, false);
            break;
        case SEND_PAUSE_ENCRYPTION:
            connection->encryption_status |= RESTART_AFTER_SWITCH;
            lmp_pause_encryption(connection);
            connection->step = WAIT_PAUSE_ENCRYPTION;
            break;
        case WAIT_PAUSE_ENCRYPTION:
            if (extended != LMP_EXT_PAUSE_ENCRYPTION)
                break;
            /* fall through */
        case SEND_STOP_ENCRYPTION:
            lmp_stop_encryption(connection);
            connection->step = WAIT_STOP_ACCEPTED;
            break;
        case WAIT_STOP_ACCEPTED:
            if (extended != LMP_STOP_ENCRYPTION)
                break;
            check_stop(opcode);
            /* fall through */
        case SEND_ROLE_SWITCH:
            lmp_role_switch(connection);
            connection->step = WAIT_SWITCH_ACCEPTED;
            break;
        case WAIT_SWITCH_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_SWITCH_REQUEST)
                connection->step = WAIT_START_ACCEPTED;
            else if (opcode == LMP_REJECTED && extended == LMP_SWITCH_REQUEST)
                connection->step = SEND_START_ENCRYPTION;
            break;
        default:
            break;
    }
}

static bool connected(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case LMP_IDLE:
            if (connection->switch_role) {
                connection->switch_role = 0;
                if (connection->encryption_status & ENCRYPTED) {
                    connection->step = SEND_PAUSE_ENCRYPTION;
                    connection->stage = LMP_ENCRYPTED_SWITCH;
                    return true;
                }
                lmp_role_request(connection);
                connection->step = WAIT_SLOT_OFFSET;
            }
            if (opcode == LMP_AU_RAND)
                lmp_cipher_close(connection);
            break;
        case SEND_STOP_ENCRYPTION:
            lmp_stop_encryption(connection);
            connection->step = WAIT_STOP_ACCEPTED;
            break;
        case WAIT_STOP_ACCEPTED:
            if (extended == LMP_STOP_ENCRYPTION)
                check_stop(opcode);
            else
                connection->step = LMP_IDLE;
            break;
        case WAIT_SLOT_OFFSET:
            if (opcode == LMP_SLOT_OFFSET) {
                connection->step = WAIT_SWITCH_ACCEPTED;
            } else if (opcode == LMP_REJECTED && extended == LMP_SWITCH_REQUEST) {
                connection->switch_role = 0;
                connection->step = LMP_IDLE;
            }
            break;
        default:
            break;
    }
    return false;
}

int lmp_master(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command)
{
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet)
        lmp_decode(connection, packet, &opcode, &extended, &reason);
    int repeat = 0;
    do {
        switch (connection->stage) {
            case LMP_CONNECT:
                repeat = establish(connection, opcode, extended, reason, command);
                break;
            case LMP_LOCAL_KEY:
                lmp_master_key(connection, opcode);
                return 0;
            case LMP_LOCAL_PIN:
                lmp_master_pin(connection, opcode, extended, packet, command);
                return 0;
            case LMP_LOCAL_SSP:
                repeat = lmp_master_pair(connection, opcode, extended, packet, command);
                break;
            case LMP_LOCAL_ENCRYPTION:
                repeat = lmp_master_encrypt(connection, opcode, extended, command);
                break;
            case LMP_ENCRYPTED_SWITCH:
                encrypted_switch(connection, opcode, extended);
                return 0;
            case LMP_CONNECTED:
                if (!connected(connection, opcode, extended))
                    return 0;
                repeat = 1;
                break;
            default:
                break;
        }
    } while (repeat == 1);
    return repeat;
}
