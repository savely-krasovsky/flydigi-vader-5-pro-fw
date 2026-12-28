#include "bluetooth/lmp_slave.h"
#include "bluetooth/link_control.h"
#include "bluetooth/lmp_encryption.h"
#include "reconstruction/catalog.h"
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
    PIN_REQUEST = 22,
    KEY_REQUEST = 23,
    AUTHENTICATION_FAILURE = 5,
    EXT_NOT_ACCEPTED = 2,
    EXT_ESCO_REQUEST = 12,
    EXT_IO_CAPABILITY = 25,
};

__attribute__((noinline)) void lmp_slave_initial(LmpConnection *connection, const uint8_t *pin,
                                                 uint8_t length)
{
    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_IN_RAND >> 1);
    classic_initialization_key(pin, connection->cipher->random, length, hci_info.address,
                               connection->cipher->initial);
}

static inline void challenge(LmpConnection *connection)
{
    lmp_random(connection->cipher->random);
    lmp_response(connection, catalog.literals.block_fields, LMP_AU_RAND,
                 connection->cipher->random);
    connection->step = WAIT_RESPONSE;
}

__attribute__((noinline)) void lmp_calculate_key(LmpConnection *connection, uint8_t opcode)
{
    switch (connection->step) {
        case WAIT_CHALLENGE:
            if (opcode == LMP_AU_RAND)
                challenge(connection);
            break;
        case WAIT_RESPONSE:
            if (opcode != LMP_SRES)
                break;
            if (connection->cipher->match != RESPONSE_CORRECT) {
                lmp_detach(connection, AUTHENTICATION_FAILURE);
                return;
            }
            connection->state |= AUTHENTICATED;
            lmp_key_notification(connection);
            lmp_wait_mode(connection);
            lmp_cipher_close(connection);
            break;
    }
}

__attribute__((noinline)) uint8_t lmp_supports_ssp(const LmpConnection *connection)
{
    if ((hci_info.features[0][6] & 8) && (hci_info.features[1][0] & 1) &&
        (connection->features[6] & 8) && (connection->extended_features[0] & 1))
        return 1;
    return 0;
}

static int establish(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                     const uint32_t *command)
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
            if (*command != HCI_ACCEPT_CONNECTION)
                break;
            if (!lmp_host_request(command)->option) {
                lmp_role_switch(connection);
                break;
            }
            connection->transaction = !connection->role;
            lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED,
                         LMP_HOST_CONNECTION_REQUEST >> 1);
            connection->step = WAIT_AUTHENTICATION;
            lmp_setup_complete(connection);
            break;
        case WAIT_AUTHENTICATION:
            if (extended == EXT_IO_CAPABILITY) {
                connection->step = WAIT_IO_CAPABILITY_REPLY;
                connection->stage = LMP_REMOTE_SSP;
            } else if (opcode == LMP_IN_RAND) {
                connection->step = REQUEST_PIN;
                connection->stage = LMP_REMOTE_PIN;
                return 1;
            } else if (opcode == LMP_AU_RAND) {
                connection->step = REQUEST_LINK_KEY;
                connection->stage = LMP_REMOTE_KEY;
                return 1;
            }
            if (*command == HCI_AUTHENTICATION_REQUESTED) {
                connection->encryption_status |= AUTHENTICATE_ON_CONNECT << 8;
                lmp_emit_event(KEY_REQUEST, catalog.address_fields, connection->link->address);
                connection->step = WAIT_LINK_KEY;
            }
            break;
        case WAIT_LINK_KEY:
            if (*command == HCI_LINK_KEY_NEGATIVE_REPLY) {
                uint8_t step = REQUEST_PIN;
                uint8_t stage = LMP_LOCAL_PIN;
                if (lmp_supports_ssp(connection)) {
                    step = SEND_IO_CAPABILITY;
                    stage = LMP_LOCAL_SSP;
                }
                connection->step = step;
                connection->stage = stage;
            } else if (*command == HCI_LINK_KEY_REPLY) {
                connection->step = SEND_CHALLENGE;
                connection->stage = LMP_LOCAL_KEY;
                memcpy(connection->link_key, lmp_host_request(command)->key,
                       sizeof connection->link_key);
            } else {
                break;
            }
            return 1;
    }
    return 0;
}

static void remote_pin(LmpConnection *connection, uint8_t opcode, ReceivePacket *packet,
                       const uint32_t *command)
{
    switch (connection->step) {
        case REQUEST_PIN:
            lmp_emit_event(PIN_REQUEST, catalog.address_fields, connection->link->address);
            connection->step = WAIT_PIN_REPLY;
            break;
        case WAIT_PIN_REPLY:
            if (*command == HCI_PIN_REPLY) {
                const LmpRequest *request = lmp_host_request(command);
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
                    lmp_wait_mode(connection);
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
            connection->encryption_status |= RESTART_AFTER_SWITCH;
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
            if (opcode == LMP_ACCEPTED && extended == LMP_SWITCH_REQUEST) {
                connection->step = WAIT_START_ACCEPTED;
            } else if (opcode == LMP_REJECTED && extended == LMP_SWITCH_REQUEST) {
                lmp_resume_encryption(connection);
                connection->step = LMP_IDLE;
                connection->stage = LMP_CONNECTED;
            }
            break;
        case WAIT_START_ENCRYPTION:
            if (opcode == LMP_START_ENCRYPTION)
                lmp_slave_encryption_enabled(connection);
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
    AIR_MODE_MASK = 3,
};

const char esco_fields[] = "b102211";

static inline EscoParameters *local_parameters(LmpConnection *connection, uint8_t type)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = type;
        voice->state = NEGOTIATING_LOCAL;
    } else if (voice->owner != connection) {
        if (type == SCO)
            lmp_response(connection, catalog.literals.opcode_reason, LMP_REJECTED,
                         LMP_SCO_LINK_REQUEST >> 1);
        else
            lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                         EXT_NOT_ACCEPTED, 127, EXT_ESCO_REQUEST, SYNCHRONOUS_LIMIT);
        return NULL;
    }
    return &voice->parameters;
}

static inline void clear_voice_address(EscoParameters *parameters)
{
    parameters->handle = 0;
    parameters->lt_address = 0;
    parameters->timing = 0;
    parameters->offset = 0;
}

static inline void configure_voice(EscoParameters *parameters, uint8_t interval, uint8_t window,
                                   uint8_t packet_type, uint16_t length, uint8_t mode)
{
    parameters->interval = interval;
    parameters->window = window;
    parameters->tx_type = packet_type;
    parameters->rx_type = packet_type;
    parameters->tx_length = length;
    parameters->rx_length = length;
    parameters->air_mode = mode;
    parameters->negotiation = 0;
}

static void sco(LmpConnection *connection, uint8_t opcode, uint8_t extended, ReceivePacket *packet,
                const uint32_t *command)
{
    switch (connection->step) {
        case SEND_SCO: {
            connection->stage = LMP_CONNECTED;
            connection->step = WAIT_REMOVE_SCO;
            EscoParameters *parameters = local_parameters(connection, SCO);
            if (!parameters)
                break;
            clear_voice_address(parameters);
            configure_voice(parameters, 6, 2, HV3, 30, CVSD);
            lmp_request(connection, catalog.literals.sco_fields, LMP_SCO_LINK_REQUEST, 0, 0, 0, 6,
                        HV3, CVSD);
            break;
        }
        case REQUEST_HOST_ACCEPTANCE:
            lmp_connection_request(connection->link, SCO);
            connection->step = WAIT_CONNECTION;
            break;
        case WAIT_CONNECTION:
            if (*command == HCI_ACCEPT_CONNECTION) {
                lmp_response(connection, catalog.literals.accept_sco_fields, LINK_VOICE_OPEN,
                             LMP_ACCEPTED, LMP_SCO_LINK_REQUEST >> 1);
                connection->esco->state = SYNC_ACCEPTED;
                connection->step = WAIT_REMOVE_SCO;
            } else if (*command == HCI_REJECT_CONNECTION) {
                lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED,
                             LMP_SCO_LINK_REQUEST >> 1, lmp_host_request(command)->option);
                lmp_esco_close(connection, 0);
            }
            break;
        case WAIT_REMOVE_SCO:
            if (opcode != LMP_REMOVE_SCO_LINK_REQUEST)
                break;
            lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED,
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
    uint8_t mode =
        request && (request->voice.setting[0] & AIR_MODE_MASK) == TRANSPARENT ? TRANSPARENT : CVSD;
    EscoParameters *parameters = local_parameters(connection, ESCO);
    if (!parameters)
        return;
    bool edr = (hci_info.features[0][5] & ESCO_2_MBPS) && (connection->features[5] & ESCO_2_MBPS);
    clear_voice_address(parameters);
    configure_voice(parameters, edr ? 12 : 6, edr ? 4 : 2, edr ? ESCO_2_EV3 : ESCO_EV3,
                    edr ? 60 : 30, mode);
    lmp_request(connection, catalog.esco_fields, LMP_ESCAPE_EXTENDED, EXT_ESCO_REQUEST, 0, 0, 0, 0,
                parameters->interval, parameters->window, parameters->tx_type, parameters->rx_type,
                parameters->tx_length, parameters->rx_length, mode, 0);
}

static bool adjust_esco(LmpConnection *connection, EscoParameters *parameters)
{
    uint8_t rx_type = parameters->rx_type;
    uint8_t limit = 2;
    if (rx_type != ESCO_EV3) {
        limit = 6;
        if (radio_multiple_links())
            limit = 4;
    }
    bool changed = false;
    {
        register const FirmwareCatalog *table __asm__("r3") = &catalog;
        __asm__ volatile("" : : "r"(table));
    }
    if (parameters->window > limit) {
        parameters->window = limit;
        changed = true;
    }
    if ((parameters->tx_type == ESCO_EV4 || parameters->tx_type == ESCO_EV5) &&
        parameters->interval != 16) {
        parameters->interval = 16;
        parameters->tx_length = 80;
        parameters->rx_length = 80;
        changed = true;
    }
    if (!changed)
        return false;
    lmp_response(connection, catalog.esco_fields, LMP_ESCAPE_EXTENDED, EXT_ESCO_REQUEST,
                 parameters->handle, parameters->lt_address, parameters->timing, parameters->offset,
                 parameters->interval, parameters->window, parameters->tx_type, rx_type,
                 parameters->tx_length, parameters->rx_length, parameters->air_mode, 1);
    return true;
}

static void accept_esco(LmpConnection *connection)
{
    lmp_response(connection, catalog.literals.accept_esco_fields, LINK_VOICE_OPEN,
                 LMP_ESCAPE_EXTENDED, EXT_ACCEPTED, 127, EXT_ESCO_REQUEST);
}

static void esco(LmpConnection *connection, uint8_t extended, uint8_t reason, ReceivePacket *packet,
                 const uint32_t *command)
{
    uint8_t step;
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
            if (*command == HCI_ACCEPT_SYNCHRONOUS_CONNECTION) {
                if (connection->esco != NULL &&
                    adjust_esco(connection, &connection->esco->parameters)) {
                    step = WAIT_ESCO_PARAMETERS;
                    goto set_step;
                }
                if (!connection->esco_state)
                    accept_esco(connection);
                connection->step = WAIT_REMOVE_ESCO;
            } else if (*command == HCI_REJECT_CONNECTION) {
                lmp_response(connection, catalog.literals.extended_reject_fields,
                             LMP_ESCAPE_EXTENDED, EXT_NOT_ACCEPTED, 127, EXT_ESCO_REQUEST,
                             lmp_host_request(command)->option);
                lmp_esco_close(connection, 0);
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
            step = WAIT_REMOVE_ESCO;
        set_step:
            connection->step = step;
            break;
        case WAIT_REMOVE_ESCO:
            if (extended != EXT_REMOVE_ESCO)
                break;
            connection->esco->state = SYNC_STOPPING;
            lmp_response(connection, catalog.literals.remove_esco_fields, LMP_ESCAPE_EXTENDED,
                         EXT_ACCEPTED, 127, EXT_REMOVE_ESCO);
            goto stop;
        case WAIT_REMOVE_ESCO_RESPONSE:
            if (extended != EXT_ACCEPTED || reason != EXT_REMOVE_ESCO)
                break;
        stop:
            lmp_voice_stop(connection, packet->data[3]);
            break;
        case SEND_ESCO:
            request_esco(connection, lmp_host_request(command));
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
    uint8_t op = 0, ext = 0, why = 0;
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet) {
        lmp_decode(connection, packet, &op, &ext, &why);
        opcode = op;
        extended = ext;
        reason = why;
    }
    int repeat = 0;
    do {
        /* Keep both opcode bytes and the command and format pointers live on retries. */
        register uint8_t dispatch_opcode __asm__("r6") = opcode;
        register uint8_t dispatch_extended __asm__("r14") = extended;
        register const uint32_t *dispatch_command __asm__("r11") = command;
        register const FirmwareCatalog *dispatch_catalog __asm__("r3") = &catalog;
        __asm__(""
                : "+r"(dispatch_opcode), "+r"(dispatch_extended)
                : "r"(dispatch_command), "r"(dispatch_catalog));
        opcode = dispatch_opcode;
        extended = dispatch_extended;
        switch (connection->stage) {
            case LMP_CONNECT:
                repeat = establish(connection, opcode, extended, command);
                break;
            case LMP_LOCAL_KEY:
                lmp_master_key(connection, opcode);
                return 0;
            case LMP_REMOTE_KEY:
                repeat = lmp_slave_key(connection, opcode, command);
                break;
            case LMP_REMOTE_PIN:
                remote_pin(connection, opcode, packet, command);
                return 0;
            case LMP_REMOTE_SSP:
                lmp_slave_pair(connection, opcode, extended, packet, command);
                return 0;
            case LMP_LOCAL_ENCRYPTION:
                repeat = lmp_master_encrypt(connection, opcode, extended, command);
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
                sco(connection, opcode, extended, packet, command);
                return 0;
            case LMP_REMOTE_ESCO:
                esco(connection, extended, reason, packet, command);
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
