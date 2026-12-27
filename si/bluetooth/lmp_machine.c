#include "bluetooth/lmp_machine.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/commands.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/lmp_role.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include <string.h>

enum {
    EXT_FEATURES_RESPONSE = 4,
    EXT_PACKET_TABLE = 11,
    EXT_PAUSE = 23,
};
enum {
    CONNECTING = 1,
    TIMING_SENT = 1 << 8,
    CONNECTION_ACCEPTED = 1 << 14,
    AUTHENTICATE = 1,
    ENCRYPTED = 4,
    PAUSING = 1 << 6,
    ROLE_SWITCH_FAILED = 53,
};

static const char stop_fields[] = "ev1";

uint8_t lmp_supports_ssp(const LmpConnection *connection)
{
    if ((hci_info.features[0][6] & 8) && (hci_info.features[1][0] & 1) &&
        (connection->features[6] & 8) && (connection->extended_features[0] & 1))
        return 1;
    return 0;
}

void lmp_encryption_enabled(unsigned handle)
{
    lmp_emit_event(8, literals.status_fields, 0, (uint16_t)handle, 1);
}

void lmp_pause_encryption(LmpConnection *connection)
{
    if (connection->encryption & ENCRYPTED)
        lmp_request(connection, literals.opcode_reason, LMP_ESCAPE_EXTENDED, EXT_PAUSE);
}

void lmp_stop_encryption(LmpConnection *connection)
{
    lmp_response(connection, stop_fields, 1, 8, LMP_STOP_ENCRYPTION);
}

/* The dispatcher repeats immediately on a transition which needs no new
 * host command or packet. All other steps wait for the next event. */
static bool establish(LmpConnection *connection, uint8_t opcode, uint8_t extended, uint8_t reason,
                      const LmpRequest *request)
{
    if (request->opcode == 0x411)
        connection->encryption_flags |= AUTHENTICATE;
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
            if (!(connection->features[7] & 0x80)) {
                connection->step = SEND_CONNECTION;
                return true;
            }
            /* fall through */
        case SEND_EXTENDED_FEATURES:
            lmp_request_extended_features(connection);
            connection->step = WAIT_EXTENDED_FEATURES;
            break;
        case WAIT_EXTENDED_FEATURES:
            if (extended != EXT_FEATURES_RESPONSE)
                break;
            /* fall through */
        case SEND_CONNECTION:
            connection->state |= CONNECTING;
            lmp_request(connection, opcode_only, LMP_HOST_CONNECTION_REQUEST);
            connection->step = WAIT_CONNECTION;
            break;
        case WAIT_CONNECTION:
            if (extended != LMP_HOST_CONNECTION_REQUEST || opcode == LMP_REJECTED)
                break;
            connection->state |= CONNECTION_ACCEPTED;
            /* fall through */
        case SEND_PACKET_TABLE:
            lmp_request(connection, literals.ll_vendor_fields, LMP_ESCAPE_EXTENDED,
                        EXT_PACKET_TABLE, 1);
            connection->step = WAIT_PACKET_TABLE;
            break;
        case WAIT_PACKET_TABLE:
            if (reason != EXT_PACKET_TABLE)
                break;
            /* fall through */
        case SEND_SUPERVISION_TIMEOUT:
        case SEND_TIMING:
            if (!(connection->state & TIMING_SENT)) {
                connection->state |= TIMING_SENT;
                lmp_request(connection, literals.ll_vendor_fields, LMP_TIMING_REQUEST,
                            classic_device.drift, classic_device.jitter);
            }
            connection->step = WAIT_TIMING;
            connection->accuracy_retries = 2;
            break;
        case WAIT_TIMING:
            if (opcode != LMP_TIMING_RESPONSE && connection->accuracy_retries) {
                --connection->accuracy_retries;
                break;
            }
            /* fall through */
        case SEND_MAX_SLOTS:
            connection->link->max_slots = (connection->features[0] & 2)   ? 5
                                          : (connection->features[0] & 1) ? 3
                                                                          : 1;
            lmp_request(connection, literals.opcode_reason, LMP_MAX_SLOTS,
                        connection->link->max_slots);
            /* fall through */
        case REQUEST_MAX_SLOTS:
            lmp_request(connection, literals.opcode_reason, LMP_MAX_SLOTS_REQUEST,
                        connection->link->max_slots);
            connection->step = WAIT_MAX_SLOTS;
            break;
        case WAIT_MAX_SLOTS:
            if (extended != LMP_MAX_SLOTS_REQUEST)
                break;
            connection->step = REQUEST_LINK_KEY;
            /* fall through */
        case REQUEST_LINK_KEY:
            if (connection->switch_role) {
                connection->switch_role = 0;
                if (!connection->role_switch) {
                    lmp_role_request(connection);
                    connection->step = WAIT_SWITCH_COMPLETE;
                }
                break;
            }
            goto request_key;
        case WAIT_SWITCH_COMPLETE:
            if (opcode != LMP_REJECTED || extended != LMP_SWITCH_REQUEST)
                break;
        request_key:
            if (connection->encryption_flags & AUTHENTICATE) {
                lmp_key_request(connection->link);
                connection->step = WAIT_LINK_KEY;
            }
            break;
        case WAIT_LINK_KEY:
            if (request->opcode == 0x40b) {
                connection->step = SEND_CHALLENGE;
                connection->stage = LMP_LOCAL_KEY;
                memcpy(connection->link_key, request->key, sizeof connection->link_key);
            } else if (request->opcode == 0x40c) {
                if (lmp_supports_ssp(connection)) {
                    connection->step = SEND_IO_CAPABILITY;
                    connection->stage = LMP_LOCAL_SSP;
                } else {
                    connection->step = REQUEST_PIN;
                    connection->stage = LMP_LOCAL_PIN;
                }
            } else {
                break;
            }
            return true;
    }
    return false;
}

static void check_stop(uint8_t opcode)
{
    if (opcode == LMP_REJECTED) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

void lmp_set_handler(LmpConnection *connection, LmpHandler handler)
{
    connection->role_handler = handler;
}

static void finish_switch(LmpConnection *connection, bool change_handler)
{
    lmp_encryption_enabled(connection->handle);
    connection->step = LMP_IDLE;
    connection->stage = LMP_CONNECTED;
    if (change_handler && connection->role)
        lmp_set_handler(connection, lmp_slave);
    RoleSwitch *change = connection->role_switch;
    if (change && change->changed) {
        change->changed = 0;
        lmp_role_changed(connection->role, connection->link,
                         change->state == 2 ? 0 : ROLE_SWITCH_FAILED);
        lmp_role_close(connection);
    }
}

int lmp_master_encrypt(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                       const LmpRequest *request)
{
    enum { REMOTE_REQUEST = 32, KEY_SIZE = 16, SWITCH_HANDLER = 2 };
    switch (connection->step) {
        case WAIT_MODE_REQUEST:
            if (opcode == LMP_ENCRYPTION_MODE_REQUEST) {
                cpu_assert_debug();
                for (;;) {
                }
            }
            if (request->opcode != 0x413)
                break;
            /* fall through */
        case SEND_ENCRYPTION_MODE:
            lmp_request_encryption(connection);
            connection->step = WAIT_ENCRYPTION_MODE;
            break;
        case WAIT_ENCRYPTION_MODE:
            if (extended != LMP_ENCRYPTION_MODE_REQUEST)
                break;
            if (connection->role == 1) {
                connection->stage = LMP_REMOTE_ENCRYPTION;
                connection->step = WAIT_KEY_SIZE_REQUEST;
                lmp_set_handler(connection, lmp_slave);
                return SWITCH_HANDLER;
            }
            /* fall through */
        case SEND_KEY_SIZE:
            connection->key_size = KEY_SIZE;
            if (connection->encryption & REMOTE_REQUEST)
                lmp_response(connection, literals.opcode_reason, LMP_KEY_SIZE_REQUEST, KEY_SIZE);
            else
                lmp_request(connection, literals.opcode_reason, LMP_KEY_SIZE_REQUEST, KEY_SIZE);
            connection->step = WAIT_KEY_SIZE;
            break;
        case WAIT_KEY_SIZE:
            if (opcode != LMP_KEY_SIZE_REQUEST &&
                (opcode == LMP_REJECTED || extended != LMP_KEY_SIZE_REQUEST))
                break;
            /* fall through */
        case SEND_START_ENCRYPTION:
            lmp_start_encryption(connection);
            connection->step = WAIT_START_ACCEPTED;
            break;
        case WAIT_START_ACCEPTED:
            if (opcode != LMP_REJECTED && extended == LMP_START_ENCRYPTION)
                finish_switch(connection, true);
            break;
    }
    return 0;
}

static void encrypted_switch(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case SEND_START_ENCRYPTION:
            lmp_start_encryption(connection);
            break;
        case WAIT_START_ACCEPTED: {
            if (opcode == LMP_REJECTED || extended != LMP_START_ENCRYPTION)
                break;
            finish_switch(connection, false);
            break;
        }
        case SEND_PAUSE_ENCRYPTION:
            connection->encryption |= PAUSING;
            lmp_pause_encryption(connection);
            connection->step = WAIT_PAUSE_ENCRYPTION;
            break;
        case WAIT_PAUSE_ENCRYPTION:
            if (extended != EXT_PAUSE)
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
            if (extended == LMP_SWITCH_REQUEST) {
                if (opcode == LMP_ACCEPTED)
                    connection->step = WAIT_START_ACCEPTED;
                if (opcode == LMP_REJECTED)
                    connection->step = SEND_START_ENCRYPTION;
            }
            break;
    }
}

static bool connected(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case LMP_IDLE:
            if (connection->switch_role) {
                connection->switch_role = 0;
                if (connection->encryption & ENCRYPTED) {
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
            if (opcode == LMP_REJECTED && extended == LMP_SWITCH_REQUEST) {
                connection->switch_role = 0;
                connection->step = LMP_IDLE;
            } else if (opcode == LMP_SLOT_OFFSET) {
                connection->step = WAIT_SWITCH_ACCEPTED;
            }
            break;
    }
    return false;
}

int lmp_master(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command)
{
    const LmpRequest *request =
        command && !*command ? &(const LmpRequest){.opcode = 0} : (const LmpRequest *)command;
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet)
        lmp_decode(connection, packet, &opcode, &extended, &reason);
    int repeat = 0;
    do {
        switch (connection->stage) {
            case LMP_CONNECT:
                repeat = establish(connection, opcode, extended, reason, request);
                break;
            case LMP_LOCAL_KEY:
                lmp_master_key(connection, opcode);
                return 0;
            case LMP_LOCAL_PIN:
                lmp_master_pin(connection, opcode, extended, packet, request);
                return 0;
            case LMP_LOCAL_SSP:
                repeat = lmp_master_pair(connection, opcode, extended, packet, request);
                break;
            case LMP_LOCAL_ENCRYPTION:
                repeat = lmp_master_encrypt(connection, opcode, extended, request);
                break;
            case LMP_ENCRYPTED_SWITCH:
                encrypted_switch(connection, opcode, extended);
                return 0;
            case LMP_CONNECTED:
                repeat = connected(connection, opcode, extended);
                break;
        }
    } while (repeat == 1);
    return repeat;
}
