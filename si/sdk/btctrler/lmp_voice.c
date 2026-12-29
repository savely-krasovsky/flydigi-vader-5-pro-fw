#include "sdk/btctrler/lmp_voice.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/controller_mail.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_reply.h"

/* The parameters of LMP_SCO_link_req and LMP_eSCO_link_req. */
typedef struct {
    uint8_t handle, timing, offset, interval, packet_type, air_mode;
} ScoRequest;

typedef struct {
    uint8_t handle, lt_address, timing, offset, interval, window, tx_type, rx_type;
    uint16_t tx_length, rx_length;
    uint8_t air_mode, negotiation;
} __attribute__((packed)) EscoRequest;

_Static_assert(sizeof(ScoRequest) == 6 && sizeof(EscoRequest) == 14 &&
                   offsetof(EscoRequest, tx_length) == 8 && offsetof(EscoRequest, air_mode) == 12,
               "Synchronous link requests");

/* The payload of HV1, HV2 and HV3 */
static const uint16_t sco_lengths[] = {10, 20, 30};

void lmp_receive_sco(LmpConnection *connection, const uint8_t *payload)
{
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoConnection *voice = connection->esco;
    if (!voice) {
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = LINK_TYPE_SCO;
        voice->state = ESCO_NEGOTIATING_REMOTE;
    }
    EscoParameters *parameters = &voice->parameters;
    const ScoRequest *request = (const ScoRequest *)payload;
    parameters->handle = request->handle;
    parameters->timing = request->timing;
    parameters->offset = request->offset;
    parameters->interval = request->interval;
    parameters->tx_type = request->packet_type;
    parameters->rx_type = request->packet_type;
    parameters->air_mode = request->air_mode;
    parameters->tx_length = sco_lengths[request->packet_type];
    parameters->rx_length = sco_lengths[request->packet_type];
}

void lmp_receive_esco(LmpConnection *connection, const uint8_t *payload)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        controller_voice_request();
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = LINK_TYPE_ESCO;
        voice->state = ESCO_NEGOTIATING_REMOTE;
    }
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoParameters *parameters = &voice->parameters;
    const EscoRequest *request = (const EscoRequest *)payload;
    parameters->handle = request->handle;
    parameters->lt_address = request->lt_address;
    parameters->timing = request->timing;
    parameters->offset = request->offset;
    parameters->interval = request->interval;
    parameters->window = request->window;
    parameters->tx_type = request->tx_type;
    parameters->rx_type = request->rx_type;
    parameters->tx_length = request->tx_length;
    parameters->rx_length = request->rx_length;
    parameters->air_mode = request->air_mode;
    parameters->negotiation = request->negotiation;

    /* EV3 and EV5 share the local capability bit for each EDR rate.
     * EV3 at the basic rate is taken at one interval only. */
    uint8_t features = hci_info.features[0][5];
    if ((!(features & ESCO_2_MBPS) && parameters->rx_type == ESCO_2_EV3) ||
        (!(features & ESCO_3_MBPS) && parameters->rx_type == ESCO_3_EV3) ||
        (!(features & ESCO_2_MBPS) && parameters->rx_type == ESCO_2_EV5) ||
        (!(features & ESCO_3_MBPS) && parameters->rx_type == ESCO_3_EV5)) {
        lmp_reject_extended(connection, LMP_EXT_ESCO_REQUEST, HCI_UNSUPPORTED_REMOTE_FEATURE);
    } else {
        if (parameters->rx_type != ESCO_EV3 || parameters->interval == ESCO_EV3_INTERVAL)
            return;
        lmp_reject_extended(connection, LMP_EXT_ESCO_REQUEST, HCI_UNSUPPORTED_LMP_PARAMETER);
    }
    connection->esco->state = ESCO_FAILED;
}
