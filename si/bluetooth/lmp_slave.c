#include "bluetooth/lmp_slave.h"
#include "reconstruction/literals.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_legacy.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/lmp_role.h"
#include "bluetooth/lmp_voice.h"
#include "bluetooth/transport.h"
#include "sdk/classic.h"
#include "system/fault.h"
#include <string.h>

enum {
    AUTHENTICATED = 1 << 4,
    AUTHENTICATE = 1,
    NOTIFY_KEY = 2,
    LOCAL_CHALLENGE = 4,
    PAUSING = 1 << 6,
    PIN_REQUEST = 22,
    KEY_REQUEST = 23,
    AUTHENTICATION_FAILURE = 5,
    KEY_MISSING = 6,
    EXT_NOT_ACCEPTED = 2,
    EXT_ESCO_REQUEST = 12,
    EXT_IO_CAPABILITY = 25,
};

void lmp_slave_initial(LmpConnection *connection, const uint8_t *pin, uint8_t length)
{
    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_IN_RAND >> 1);
    classic_initialization_key(pin, connection->cipher->random, length, hci_info.address,
                               connection->cipher->initial);
}

void lmp_slave_combination(LmpConnection *connection, const uint8_t *data)
{
    uint8_t random[16], peer_random[16], ours[16], theirs[16];
    lmp_random(random);
    lmp_combine(random, connection->cipher->initial, connection->cipher->peer);
    lmp_response(connection, lmp_block_fields, LMP_COMB_KEY, connection->cipher->peer);
    lmp_combine(data, connection->cipher->initial, peer_random);
    classic_combination_key(connection->link->address, peer_random, theirs);
    classic_combination_key(hci_info.address, random, ours);
    lmp_combine(ours, theirs, connection->link_key);
}

static void wait_mode(LmpConnection *connection)
{
    connection->step = WAIT_MODE_REQUEST;
    connection->stage = LMP_REMOTE_ENCRYPTION;
}

int lmp_slave_key(LmpConnection *connection, uint8_t opcode, const LmpRequest *request)
{
    switch (connection->step) {
        case REQUEST_LINK_KEY:
            lmp_key_request(connection->link);
            connection->step = WAIT_LINK_KEY;
            break;
        case WAIT_LINK_KEY:
            if (request->opcode == 0x40c) {
                lmp_response(connection, literals.ll_vendor_fields, LMP_REJECTED, LMP_AU_RAND >> 1,
                             KEY_MISSING);
                connection->step = WAIT_AUTHENTICATION;
                connection->stage = LMP_CONNECT;
                break;
            }
            if (request->opcode != 0x40b)
                break;
            memcpy(connection->link_key, request->key, sizeof connection->link_key);
            if (connection->encryption_flags & LOCAL_CHALLENGE) {
                uint8_t random[16];
                lmp_random(random);
                lmp_request(connection, lmp_block_fields, LMP_AU_RAND, random);
                connection->step = WAIT_RESPONSE;
                break;
            }
            if (connection->encryption & NOTIFY_KEY)
                lmp_key_notification(connection);
            connection->transaction = !connection->role;
            lmp_respond_to_challenge(connection, connection->cipher->random);
            wait_mode(connection);
            lmp_cipher_close(connection);
            return 1;
        case WAIT_RESPONSE:
            if (opcode == LMP_SRES) {
                if (connection->cipher->match == RESPONSE_CORRECT)
                    wait_mode(connection);
                lmp_cipher_close(connection);
            }
            break;
    }
    return 0;
}

static void challenge(LmpConnection *connection)
{
    lmp_random(connection->cipher->random);
    lmp_response(connection, literals.block_fields, LMP_AU_RAND, connection->cipher->random);
    connection->step = WAIT_RESPONSE;
}

void lmp_calculate_key(LmpConnection *connection, uint8_t opcode)
{
    if (connection->step == WAIT_CHALLENGE && opcode == LMP_AU_RAND) {
        challenge(connection);
    } else if (connection->step == WAIT_RESPONSE && opcode == LMP_SRES) {
        if (connection->cipher->match != RESPONSE_CORRECT) {
            lmp_detach(connection, AUTHENTICATION_FAILURE);
            return;
        }
        connection->state |= AUTHENTICATED;
        lmp_key_notification(connection);
        wait_mode(connection);
        lmp_cipher_close(connection);
    }
}

static void encryption_enabled(LmpConnection *connection)
{
    connection->step = LMP_IDLE;
    connection->stage = LMP_CONNECTED;
    lmp_encryption_enabled(connection->handle);
}

int lmp_slave_encrypt(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case WAIT_MODE_REQUEST:
            if (opcode != LMP_ENCRYPTION_MODE_REQUEST)
                break;
            if (!connection->role) {
                connection->stage = LMP_LOCAL_ENCRYPTION;
                connection->step = SEND_KEY_SIZE;
                lmp_set_handler(connection, lmp_master);
                return 2;
            }
            connection->step = WAIT_KEY_SIZE_REQUEST;
            break;
        case WAIT_ENCRYPTION_MODE:
            if (opcode != LMP_REJECTED && extended == LMP_ENCRYPTION_MODE_REQUEST)
                connection->step = WAIT_KEY_SIZE_REQUEST;
            break;
        case WAIT_KEY_SIZE_REQUEST:
            if (opcode == LMP_KEY_SIZE_REQUEST)
                connection->step = WAIT_START_ENCRYPTION;
            break;
        case WAIT_START_ENCRYPTION:
            if (opcode == LMP_START_ENCRYPTION)
                encryption_enabled(connection);
            break;
    }
    return 0;
}

static int establish(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                     const LmpRequest *request)
{
    switch (connection->step) {
        case WAIT_HOST_CONNECTION:
            if (opcode == LMP_ACCEPTED && extended == LMP_HOST_CONNECTION_REQUEST)
                connection->step = WAIT_AUTHENTICATION;
            else if (opcode == LMP_HOST_CONNECTION_REQUEST) {
                lmp_connection_request(connection->link, 1);
                connection->step = WAIT_HOST_ACCEPTED;
            }
            break;
        case WAIT_HOST_ACCEPTED:
            if (request->opcode != 0x409)
                break;
            if (!request->option) {
                lmp_role_switch(connection);
                break;
            }
            connection->transaction = !connection->role;
            lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED,
                         LMP_HOST_CONNECTION_REQUEST >> 1);
            connection->step = WAIT_AUTHENTICATION;
            lmp_setup_complete(connection);
            break;
        case WAIT_AUTHENTICATION:
            if (extended == EXT_IO_CAPABILITY) {
                connection->step = WAIT_IO_CAPABILITY_REPLY;
                connection->stage = LMP_REMOTE_SSP;
            } else if (opcode == LMP_AU_RAND) {
                connection->step = REQUEST_LINK_KEY;
                connection->stage = LMP_REMOTE_KEY;
                return 1;
            } else if (opcode == LMP_IN_RAND) {
                connection->step = REQUEST_PIN;
                connection->stage = LMP_REMOTE_PIN;
                return 1;
            }
            if (request->opcode == 0x411) {
                connection->encryption_flags |= AUTHENTICATE;
                lmp_emit_event(KEY_REQUEST, address_fields, connection->link->address);
                connection->step = WAIT_LINK_KEY;
            }
            break;
        case WAIT_LINK_KEY:
            if (request->opcode == 0x40c) {
                if (lmp_supports_ssp(connection)) {
                    connection->step = SEND_IO_CAPABILITY;
                    connection->stage = LMP_LOCAL_SSP;
                } else {
                    connection->step = REQUEST_PIN;
                    connection->stage = LMP_LOCAL_PIN;
                }
            } else if (request->opcode == 0x40b) {
                connection->step = SEND_CHALLENGE;
                connection->stage = LMP_LOCAL_KEY;
                memcpy(connection->link_key, request->key, sizeof connection->link_key);
            } else {
                break;
            }
            return 1;
    }
    return 0;
}

static void remote_pin(LmpConnection *connection, uint8_t opcode, ReceivePacket *packet,
                       const LmpRequest *request)
{
    switch (connection->step) {
        case REQUEST_PIN:
            lmp_emit_event(PIN_REQUEST, address_fields, connection->link->address);
            connection->step = WAIT_PIN_REPLY;
            break;
        case WAIT_PIN_REPLY:
            if (request->opcode == 0x40d) {
                lmp_slave_initial(connection, request->pin.data, request->pin.length);
                connection->step = WAIT_COMBINATION;
            }
            break;
        case WAIT_COMBINATION:
            if (opcode == LMP_COMB_KEY) {
                lmp_slave_combination(connection, packet->data + 1);
                connection->step = WAIT_CHALLENGE;
            }
            break;
        case WAIT_CHALLENGE:
            if (opcode == LMP_AU_RAND)
                challenge(connection);
            break;
        case WAIT_RESPONSE:
            if (opcode == LMP_SRES) {
                if (connection->cipher->match == RESPONSE_CORRECT) {
                    wait_mode(connection);
                    lmp_key_notification(connection);
                }
                lmp_cipher_close(connection);
            }
            break;
    }
}

static void encrypted_switch(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case SEND_PAUSE_ENCRYPTION:
            connection->encryption |= PAUSING;
            lmp_pause_encryption(connection);
            connection->step = WAIT_STOP_ENCRYPTION;
            break;
        case WAIT_STOP_ENCRYPTION:
            if (opcode != LMP_STOP_ENCRYPTION)
                break;
            /* fall through */
        case SEND_ROLE_SWITCH:
            lmp_role_switch(connection);
            connection->step = WAIT_SWITCH_ACCEPTED;
            break;
        case WAIT_SWITCH_ACCEPTED:
            if (extended == LMP_SWITCH_REQUEST) {
                if (opcode == LMP_ACCEPTED)
                    connection->step = WAIT_START_ACCEPTED;
                if (opcode == LMP_REJECTED) {
                    lmp_resume_encryption(connection);
                    connection->step = LMP_IDLE;
                    connection->stage = LMP_CONNECTED;
                }
            }
            break;
        case WAIT_START_ENCRYPTION:
            if (opcode == LMP_START_ENCRYPTION)
                encryption_enabled(connection);
            break;
    }
}

enum {
    NEGOTIATING_LOCAL = 2,
    SYNC_ACCEPTED = 3,
    SYNC_FAILED = 4,
    SYNC_STOPPING = 5,
    SCO = 0,
    ESCO = 2,
    EXT_ACCEPTED = 1,
    EXT_REMOVE_ESCO = 13,
    SYNCHRONOUS_LIMIT = 10,
    CVSD = 2,
    TRANSPARENT = 3,
    HV3 = 2,
    EV3 = 7,
    EDR_EV3 = 38,
};

static const char esco_fields[] = "b102211";

static EscoParameters *local_parameters(LmpConnection *connection, uint8_t type)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        connection->esco = voice = lmp_esco_open(connection);
        voice->link_type = type;
        voice->state = NEGOTIATING_LOCAL;
    } else if (voice->owner != connection) {
        if (type == SCO)
            lmp_response(connection, literals.opcode_reason, LMP_REJECTED,
                         LMP_SCO_LINK_REQUEST >> 1);
        else
            lmp_response(connection, literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                         EXT_NOT_ACCEPTED, 127, EXT_ESCO_REQUEST, SYNCHRONOUS_LIMIT);
        return NULL;
    }
    EscoParameters *parameters = &voice->parameters;
    parameters->handle = 0;
    parameters->lt_address = 0;
    parameters->timing = 0;
    parameters->offset = 0;
    parameters->negotiation = 0;
    return parameters;
}

static void sco(LmpConnection *connection, uint8_t opcode, uint8_t extended, ReceivePacket *packet,
                const LmpRequest *request)
{
    switch (connection->step) {
        case SEND_SCO: {
            connection->stage = LMP_CONNECTED;
            connection->step = WAIT_REMOVE_SCO;
            EscoParameters *parameters = local_parameters(connection, SCO);
            if (!parameters)
                break;
            parameters->interval = 6;
            parameters->window = 2;
            parameters->tx_type = parameters->rx_type = HV3;
            parameters->tx_length = parameters->rx_length = 30;
            parameters->air_mode = CVSD;
            lmp_request(connection, literals.sco_fields, LMP_SCO_LINK_REQUEST, 0, 0, 0, 6, HV3,
                        CVSD);
            break;
        }
        case REQUEST_HOST_ACCEPTANCE:
            lmp_connection_request(connection->link, SCO);
            connection->step = WAIT_CONNECTION;
            break;
        case WAIT_CONNECTION:
            if (request->opcode == 0x40a) {
                lmp_response(connection, literals.ll_vendor_fields, LMP_REJECTED,
                             LMP_SCO_LINK_REQUEST >> 1, request->option);
                lmp_esco_close(connection, 0);
            } else if (request->opcode == 0x409) {
                lmp_response(connection, literals.accept_sco_fields, LINK_VOICE_OPEN, LMP_ACCEPTED,
                             LMP_SCO_LINK_REQUEST >> 1);
                connection->esco->state = SYNC_ACCEPTED;
                connection->step = WAIT_REMOVE_SCO;
            }
            break;
        case WAIT_REMOVE_SCO:
            if (opcode != LMP_REMOVE_SCO_LINK_REQUEST)
                break;
            lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED,
                         LMP_REMOVE_SCO_LINK_REQUEST >> 1);
            goto close;
        case WAIT_REMOVE_SCO_RESPONSE:
            if (opcode != LMP_ACCEPTED || extended != LMP_REMOVE_SCO_LINK_REQUEST)
                break;
        close:
            radio_voice_close(connection->link);
            lmp_limit_peers(connection, 5);
            lmp_limit_slots(connection, 5);
            lmp_esco_close(connection, packet->data[1]);
            break;
    }
}

static void request_esco(LmpConnection *connection, const LmpRequest *request)
{
    connection->stage = LMP_CONNECTED;
    connection->step = WAIT_REMOVE_ESCO;
    uint8_t mode = request && (request->voice.setting & 3) == 3 ? TRANSPARENT : CVSD;
    EscoParameters *parameters = local_parameters(connection, ESCO);
    if (!parameters)
        return;
    bool edr = hci_info.features[0][5] & connection->features[5] & 0x20;
    parameters->interval = edr ? 12 : 6;
    parameters->window = edr ? 4 : 2;
    parameters->tx_type = parameters->rx_type = edr ? EDR_EV3 : EV3;
    parameters->tx_length = parameters->rx_length = edr ? 60 : 30;
    parameters->air_mode = mode;
    lmp_request(connection, esco_fields, LMP_ESCAPE_EXTENDED, EXT_ESCO_REQUEST, 0, 0, 0, 0,
                parameters->interval, parameters->window, parameters->tx_type, parameters->rx_type,
                parameters->tx_length, parameters->rx_length, mode, 0);
}

static bool adjust_esco(LmpConnection *connection, EscoParameters *parameters)
{
    unsigned limit = parameters->rx_type == EV3 ? 2 : radio_multiple_links() ? 4 : 6;
    bool changed = false;
    if (parameters->window > limit) {
        parameters->window = limit;
        changed = true;
    }
    if ((parameters->tx_type & 0xfe) == 12 && parameters->interval != 16) {
        parameters->interval = 16;
        parameters->tx_length = parameters->rx_length = 80;
        changed = true;
    }
    if (!changed)
        return false;
    lmp_response(connection, esco_fields, LMP_ESCAPE_EXTENDED, EXT_ESCO_REQUEST, parameters->handle,
                 parameters->lt_address, parameters->timing, parameters->offset,
                 parameters->interval, parameters->window, parameters->tx_type, parameters->rx_type,
                 parameters->tx_length, parameters->rx_length, parameters->air_mode, 1);
    connection->step = WAIT_ESCO_PARAMETERS;
    return true;
}

static void accept_esco(LmpConnection *connection)
{
    lmp_response(connection, literals.accept_esco_fields, LINK_VOICE_OPEN, LMP_ESCAPE_EXTENDED,
                 EXT_ACCEPTED, 127, EXT_ESCO_REQUEST);
}

static void esco(LmpConnection *connection, uint8_t extended, uint8_t reason, ReceivePacket *packet,
                 const LmpRequest *request)
{
    switch (connection->step) {
        case REQUEST_HOST_ACCEPTANCE:
            if (connection->esco->state == SYNC_FAILED) {
                lmp_esco_close(connection, 0);
                break;
            }
            lmp_connection_request(connection->link, ESCO);
            connection->step = WAIT_HOST_ESCO;
            break;
        case WAIT_HOST_ESCO:
            if (request->opcode == 0x40a) {
                lmp_response(connection, literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                             EXT_NOT_ACCEPTED, 127, EXT_ESCO_REQUEST, request->option);
                lmp_esco_close(connection, 0);
            } else if (request->opcode == 0x429) {
                if (connection->esco && adjust_esco(connection, &connection->esco->parameters))
                    break;
                if (!connection->esco_state)
                    accept_esco(connection);
                connection->step = WAIT_REMOVE_ESCO;
            }
            break;
        case WAIT_ESCO_PARAMETERS:
            if (extended == EXT_ACCEPTED && reason == EXT_ESCO_REQUEST)
                controller_post_link(connection->link, 1, LINK_VOICE_OPEN);
            else if (extended == EXT_ESCO_REQUEST)
                accept_esco(connection);
            else
                break;
            connection->esco->state = SYNC_ACCEPTED;
            connection->step = WAIT_REMOVE_ESCO;
            break;
        case WAIT_REMOVE_ESCO:
            if (extended != EXT_REMOVE_ESCO)
                break;
            connection->esco->state = SYNC_STOPPING;
            lmp_response(connection, literals.remove_esco_fields, LMP_ESCAPE_EXTENDED, EXT_ACCEPTED,
                         127, EXT_REMOVE_ESCO);
            goto stop;
        case WAIT_REMOVE_ESCO_RESPONSE:
            if (extended != EXT_ACCEPTED || reason != EXT_REMOVE_ESCO)
                break;
        stop:
            lmp_voice_stop(connection, packet->data[3]);
            break;
        case SEND_ESCO:
            request_esco(connection, request);
            break;
    }
}
static int connected(LmpConnection *connection, uint8_t opcode, ReceivePacket *packet)
{
    if (connection->switch_role) {
        connection->switch_role = 0;
        if (connection->encryption & ENCRYPTED) {
            connection->step = SEND_PAUSE_ENCRYPTION;
            connection->stage = LMP_ENCRYPTED_SWITCH;
            return 1;
        }
        lmp_role_request(connection);
        connection->step = WAIT_SLOT_OFFSET;
        connection->stage = LMP_ENCRYPTED_SWITCH;
    }
    switch (opcode) {
        case LMP_COMB_KEY:
            connection->step = SEND_COMBINATION;
            connection->stage = LMP_CHANGE_KEY;
            return 1;
        case LMP_AU_RAND:
            lmp_cipher_close(connection);
            break;
        case LMP_SCO_LINK_REQUEST:
            connection->step = REQUEST_HOST_ACCEPTANCE;
            connection->stage = LMP_REMOTE_SCO;
            return 1;
        case LMP_ESCAPE_EXTENDED:
            if (packet->data[1] == EXT_ESCO_REQUEST) {
                connection->step = REQUEST_HOST_ACCEPTANCE;
                connection->stage = LMP_REMOTE_ESCO;
                return 1;
            }
            if (packet->data[1] == EXT_NOT_ACCEPTED && packet->data[2] == EXT_ESCO_REQUEST) {
                connection->step = WAIT_REMOVE_ESCO_RESPONSE;
                connection->stage = LMP_CONNECTED;
            }
            break;
    }
    return 0;
}

int lmp_slave(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command)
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
                repeat = establish(connection, opcode, extended, request);
                break;
            case LMP_LOCAL_KEY:
                lmp_master_key(connection, opcode);
                return 0;
            case LMP_REMOTE_KEY:
                repeat = lmp_slave_key(connection, opcode, request);
                break;
            case LMP_REMOTE_PIN:
                remote_pin(connection, opcode, packet, request);
                return 0;
            case LMP_REMOTE_SSP:
                lmp_slave_pair(connection, opcode, extended, packet, request);
                return 0;
            case LMP_LOCAL_ENCRYPTION:
                repeat = lmp_master_encrypt(connection, opcode, extended, request);
                break;
            case LMP_REMOTE_ENCRYPTION:
                repeat = lmp_slave_encrypt(connection, opcode, extended);
                break;
            case LMP_ENCRYPTED_SWITCH:
                encrypted_switch(connection, opcode, extended);
                return 0;
            case LMP_CONNECTED:
                repeat = connected(connection, opcode, packet);
                break;
            case LMP_CALCULATE_KEY:
                lmp_calculate_key(connection, opcode);
                return 0;
            case LMP_REMOTE_SCO:
                sco(connection, opcode, extended, packet, request);
                return 0;
            case LMP_REMOTE_ESCO:
                esco(connection, extended, reason, packet, request);
                return 0;
            case LMP_DISCONNECT:
                break;
            default:
                cpu_assert_debug();
                for (;;) {
                }
        }
    } while (repeat == 1);
    return repeat;
}
