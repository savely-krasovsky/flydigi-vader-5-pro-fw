#include "bluetooth/lmp_voice.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_receive.h"
#include "reconstruction/catalog.h"

enum {
    SCO = 0,
    ESCO = 2,
    NEGOTIATING = 1,
    FAILED = 4,
    INVALID_VOICE_PARAMETERS = 32,
};

const uint16_t sco_lengths[] = {10, 20, 30};

void lmp_receive_sco(LmpConnection *connection, const uint8_t *payload)
{
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoConnection *voice = connection->esco;
    if (!voice) {
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = SCO;
        voice->state = NEGOTIATING;
    }
    EscoParameters *parameters = &voice->parameters;
    parameters->handle = payload[0];
    parameters->timing = payload[1];
    parameters->offset = payload[2];
    parameters->interval = payload[3];
    parameters->tx_type = payload[4];
    parameters->rx_type = payload[4];
    parameters->air_mode = payload[5];
    parameters->tx_length = catalog.sco_lengths[payload[4]];
    parameters->rx_length = catalog.sco_lengths[payload[4]];
}

void lmp_receive_esco(LmpConnection *connection, const uint8_t *payload)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        controller_voice_request();
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = ESCO;
        voice->state = NEGOTIATING;
    }
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoParameters *parameters = &voice->parameters;
    parameters->handle = payload[0];
    parameters->lt_address = payload[1];
    parameters->timing = payload[2];
    parameters->offset = payload[3];
    parameters->interval = payload[4];
    parameters->window = payload[5];
    parameters->tx_type = payload[6];
    parameters->rx_type = payload[7];
    parameters->tx_length = payload[8] | payload[9] << 8;
    parameters->rx_length = payload[10] | payload[11] << 8;
    parameters->air_mode = payload[12];
    parameters->negotiation = payload[13];

    /* EV3 and EV5 share the local capability bit for each EDR rate.
     * Basic-rate EV3 has its own six-slot interval check. */
    uint8_t features = hci_info.features[0][5];
    if ((!(features & ESCO_2_MBPS) && parameters->rx_type == ESCO_2_EV3) ||
        (!(features & ESCO_3_MBPS) && parameters->rx_type == ESCO_3_EV3) ||
        (!(features & ESCO_2_MBPS) && parameters->rx_type == ESCO_2_EV5) ||
        (!(features & ESCO_3_MBPS) && parameters->rx_type == ESCO_3_EV5)) {
        lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                     LMP_REJECTED_EXT, 127, LMP_ESCO_LINK_REQUEST, LMP_FEATURE_NOT_SUPPORTED);
    } else {
        if (parameters->rx_type != ESCO_EV3 || parameters->interval == 6)
            return;
        lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                     LMP_REJECTED_EXT, 127, LMP_ESCO_LINK_REQUEST, INVALID_VOICE_PARAMETERS);
    }
    connection->esco->state = FAILED;
}
