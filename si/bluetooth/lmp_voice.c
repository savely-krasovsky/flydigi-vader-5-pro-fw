#include "bluetooth/lmp_voice.h"
#include "reconstruction/literals.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include <string.h>

enum {
    CONNECTION_REQUEST = 4,
    FIRST_SYNC_HANDLE = 1,
    LAST_SYNC_HANDLE = 11,
    NEGOTIATING = 1,
    FAILED = 4,
    SCO = 0,
    ESCO = 2,
    UNSUPPORTED_FEATURE = 26,
    INVALID_PARAMETERS = 32,
};

static uint8_t last_sync_handle = FIRST_SYNC_HANDLE;
static const uint16_t sco_lengths[] = {10, 20, 30};
static const char connection_request_fields[] = "A31";

EscoConnection *lmp_esco_open(LmpConnection *connection)
{
    if (!connection->esco) {
        connection->esco = lmp_malloc(sizeof *connection->esco);
        if (connection->esco) {
            memset(connection->esco, 0, sizeof *connection->esco);
            connection->esco->owner = connection;
            if (last_sync_handle >= LAST_SYNC_HANDLE)
                last_sync_handle = FIRST_SYNC_HANDLE;
            else
                ++last_sync_handle;
            connection->esco->handle = last_sync_handle;
            return connection->esco;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}

void lmp_connection_request(RadioLink *link, uint8_t link_type)
{
    lmp_emit_event(CONNECTION_REQUEST, connection_request_fields, link->address, link->device_class,
                   link_type);
}

void lmp_voice_request(LmpConnection *connection, const uint8_t *payload)
{
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoConnection *voice = connection->esco;
    if (!voice) {
        voice = lmp_esco_open(connection);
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
    parameters->tx_length = sco_lengths[payload[4]];
    parameters->rx_length = sco_lengths[payload[4]];
}

void lmp_extended_voice_request(LmpConnection *connection, const uint8_t *payload)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        controller_voice_request();
        voice = lmp_esco_open(connection);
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
    parameters->tx_length = bt_read16(payload, 8);
    parameters->rx_length = bt_read16(payload, 10);
    parameters->air_mode = payload[12];
    parameters->negotiation = payload[13];

    uint8_t features = hci_info.features[0][5];
    uint8_t type = parameters->rx_type;
    uint8_t reason;
    if (((type == 38 || type == 44) && !(features & 0x20)) ||
        ((type == 55 || type == 61) && !(features & 0x40)))
        reason = UNSUPPORTED_FEATURE;
    else if (type == 7 && parameters->interval != 6)
        reason = INVALID_PARAMETERS;
    else
        return;
    lmp_response(connection, literals.extended_reject_fields, 254, 2, 127, 12, reason);
    voice->state = FAILED;
}
