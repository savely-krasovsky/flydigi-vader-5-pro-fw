#include "sdk/btctrler/lmp_slave_voice.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/controller_mail.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_receive.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/lmp_voice.h"
#include "sdk/btctrler/radio_frame.h"

/* 2-EV3 carries twice the payload at half the rate of packets. */
enum { ESCO_2_EV3_INTERVAL = 12 };

/* The retransmission window in slots. */
enum { BASIC_WINDOW = 2, EDR_WINDOW = 4, EDR_WINDOW_LIMIT = 6 };

/* EV4 and EV5 are taken at one interval and length only. */
enum { LONG_PACKET_INTERVAL = 16, LONG_PACKET_BYTES = 80 };

static const char esco_fields[] = "b102211";

static inline EscoParameters *local_parameters(LmpConnection *connection, uint8_t type)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = type;
        voice->state = ESCO_NEGOTIATING_LOCAL;
    } else if (voice->owner != connection) {
        /* The factory leaves the reason out of this answer. */
        if (type == LINK_TYPE_SCO)
            lmp_response(connection, "11", LMP_REJECTED, LMP_SCO_LINK_REQUEST >> 1);
        else
            lmp_reject_extended(connection, LMP_EXT_ESCO_REQUEST, HCI_SYNCHRONOUS_LIMIT);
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

void lmp_remote_sco(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    const ReceivePacket *packet, const uint32_t *command)
{
    switch (connection->step) {
        case SEND_SCO: {
            connection->stage = LMP_CONNECTED;
            connection->step = WAIT_REMOVE_SCO;
            EscoParameters *parameters = local_parameters(connection, LINK_TYPE_SCO);
            if (!parameters)
                break;
            clear_voice_address(parameters);
            configure_voice(parameters, SCO_HV3_INTERVAL, BASIC_WINDOW, SCO_HV3, VOICE_HALF,
                            AIR_MODE_CVSD);
            lmp_request(connection, "b07", LMP_SCO_LINK_REQUEST, 0, 0, 0, SCO_HV3_INTERVAL, SCO_HV3,
                        AIR_MODE_CVSD);
            break;
        }
        case REQUEST_HOST_ACCEPTANCE:
            lmp_connection_request(connection->link, LINK_TYPE_SCO);
            connection->step = WAIT_CONNECTION;
            break;
        case WAIT_CONNECTION:
            if (*command == HCI_ACCEPT_CONNECTION) {
                lmp_response(connection, "V11", LINK_VOICE_OPEN, LMP_ACCEPTED,
                             LMP_SCO_LINK_REQUEST >> 1);
                connection->esco->state = ESCO_ACCEPTED;
                connection->step = WAIT_REMOVE_SCO;
            } else if (*command == HCI_REJECT_CONNECTION) {
                lmp_reject(connection, LMP_SCO_LINK_REQUEST, lmp_host_request(command)->option);
                lmp_esco_close(connection, 0);
            }
            break;
        case WAIT_REMOVE_SCO:
            if (opcode != LMP_REMOVE_SCO_LINK_REQUEST)
                break;
            lmp_accept(connection, LMP_REMOVE_SCO_LINK_REQUEST);
            lmp_voice_stop(connection, packet->data[1]);
            break;
        case WAIT_REMOVE_SCO_RESPONSE:
            if (opcode == LMP_ACCEPTED && extended == LMP_REMOVE_SCO_LINK_REQUEST)
                lmp_voice_stop(connection, packet->data[1]);
            break;
        default:
            break;
    }
}

static void request_esco(LmpConnection *connection, const LmpRequest *request)
{
    connection->stage = LMP_CONNECTED;
    connection->step = WAIT_REMOVE_ESCO;
    uint8_t mode = AIR_MODE_CVSD;
    if (request && (request->voice.setting[0] & AIR_MODE_MASK) == AIR_MODE_TRANSPARENT)
        mode = AIR_MODE_TRANSPARENT;
    EscoParameters *parameters = local_parameters(connection, LINK_TYPE_ESCO);
    if (!parameters)
        return;
    const bool edr =
        (hci_info.features[0][5] & ESCO_2_MBPS) && (connection->features[5] & ESCO_2_MBPS);
    const uint8_t interval = edr ? ESCO_2_EV3_INTERVAL : ESCO_EV3_INTERVAL;
    const uint8_t window = edr ? EDR_WINDOW : BASIC_WINDOW;
    const uint8_t packet_type = edr ? ESCO_2_EV3 : ESCO_EV3;
    const uint16_t length = edr ? 2 * VOICE_HALF : VOICE_HALF;
    clear_voice_address(parameters);
    configure_voice(parameters, interval, window, packet_type, length, mode);
    lmp_request(connection, esco_fields, LMP_ESCAPE_EXTENDED, LMP_EXT_ESCO_REQUEST, 0, 0, 0, 0,
                interval, window, packet_type, packet_type, length, length, mode, 0);
}

/* Offers other parameters if the radio cannot take these. */
static bool adjust_esco(LmpConnection *connection, EscoParameters *parameters)
{
    uint8_t rx_type = parameters->rx_type;
    uint8_t limit = BASIC_WINDOW;
    if (rx_type != ESCO_EV3) {
        limit = EDR_WINDOW_LIMIT;
        if (radio_multiple_links())
            limit = EDR_WINDOW;
    }
    bool changed = false;
    if (parameters->window > limit) {
        parameters->window = limit;
        changed = true;
    }
    if ((parameters->tx_type == ESCO_EV4 || parameters->tx_type == ESCO_EV5) &&
        parameters->interval != LONG_PACKET_INTERVAL) {
        parameters->interval = LONG_PACKET_INTERVAL;
        parameters->tx_length = LONG_PACKET_BYTES;
        parameters->rx_length = LONG_PACKET_BYTES;
        changed = true;
    }
    if (!changed)
        return false;
    lmp_response(connection, esco_fields, LMP_ESCAPE_EXTENDED, LMP_EXT_ESCO_REQUEST,
                 parameters->handle, parameters->lt_address, parameters->timing, parameters->offset,
                 parameters->interval, parameters->window, parameters->tx_type, rx_type,
                 parameters->tx_length, parameters->rx_length, parameters->air_mode, 1);
    return true;
}

static void accept_esco(LmpConnection *connection)
{
    lmp_response(connection, "Vb04", LINK_VOICE_OPEN, LMP_ESCAPE_EXTENDED, LMP_EXT_ACCEPTED,
                 LMP_ESCAPE_EXTENDED >> 1, LMP_EXT_ESCO_REQUEST);
}

void lmp_remote_esco(LmpConnection *connection, uint8_t extended, uint8_t reason,
                     const ReceivePacket *packet, const uint32_t *command)
{
    switch (connection->step) {
        case REQUEST_HOST_ACCEPTANCE:
            if (connection->esco->state == ESCO_FAILED) {
                lmp_esco_close(connection, 0);
                break;
            }
            lmp_connection_request(connection->link, LINK_TYPE_ESCO);
            connection->step = WAIT_HOST_ESCO;
            break;
        case WAIT_HOST_ESCO:
            if (*command == HCI_ACCEPT_SYNCHRONOUS_CONNECTION) {
                if (connection->esco != NULL &&
                    adjust_esco(connection, &connection->esco->parameters)) {
                    connection->step = WAIT_ESCO_PARAMETERS;
                    break;
                }
                if (!connection->esco_state)
                    accept_esco(connection);
                connection->step = WAIT_REMOVE_ESCO;
            } else if (*command == HCI_REJECT_CONNECTION) {
                lmp_reject_extended(connection, LMP_EXT_ESCO_REQUEST,
                                    lmp_host_request(command)->option);
                lmp_esco_close(connection, 0);
            }
            break;
        case WAIT_ESCO_PARAMETERS:
            if (extended == LMP_EXT_ACCEPTED && reason == LMP_EXT_ESCO_REQUEST)
                controller_post_link(connection->link, 1, LINK_VOICE_OPEN);
            else if (extended == LMP_EXT_ESCO_REQUEST)
                accept_esco(connection);
            else
                break;
            connection->esco->state = ESCO_ACCEPTED;
            connection->step = WAIT_REMOVE_ESCO;
            break;
        case WAIT_REMOVE_ESCO:
            if (extended != LMP_EXT_REMOVE_ESCO)
                break;
            connection->esco->state = ESCO_STOPPING;
            lmp_accept_extended(connection, LMP_EXT_REMOVE_ESCO);
            lmp_voice_stop(connection, packet->data[3]);
            break;
        case WAIT_REMOVE_ESCO_RESPONSE:
            if (extended == LMP_EXT_ACCEPTED && reason == LMP_EXT_REMOVE_ESCO)
                lmp_voice_stop(connection, packet->data[3]);
            break;
        case SEND_ESCO:
            request_esco(connection, lmp_host_request(command));
            break;
        default:
            break;
    }
}
