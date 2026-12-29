#include "sdk/btctrler/lmp_information.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include <string.h>

enum { NAME_LENGTH = 248, NAME_FRAGMENT = 14, CLOCK_OFFSET_MASK = 0x7fff };

static const char name_complete_fields[] = "1AC064";
static const char name_fragment_fields[] = "111C014";

static void name_response(LmpConnection *connection, const uint8_t *payload)
{
    if (!connection->remote_name) {
        connection->remote_name = lmp_malloc(NAME_LENGTH);
        if (!connection->remote_name)
            cpu_assert_debug();
        memset(connection->remote_name, 0, NAME_LENGTH);
    }
    memcpy(connection->remote_name + payload[0], payload + 2, NAME_FRAGMENT);
    /* Check the fragment header again once its name bytes are in place. */
    unsigned next = payload[0] + NAME_FRAGMENT;
    if (payload[1] > next) {
        lmp_response(connection, "11", LMP_NAME_REQUEST, next);
    } else {
        lmp_emit_event(HCI_EVENT_REMOTE_NAME, name_complete_fields, 0, connection->link->address,
                       connection->remote_name);
        lmp_free(connection->remote_name);
        connection->remote_name = NULL;
    }
}

bool lmp_information_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload)
{
    switch (opcode) {
        case LMP_NAME_REQUEST: {
            uint8_t offset = payload[0];
            lmp_response(connection, name_fragment_fields, LMP_NAME_RESPONSE, offset,
                         strlen(classic_device.name), classic_device.name + offset);
            return true;
        }
        case LMP_NAME_RESPONSE:
            name_response(connection, payload);
            return true;
        case LMP_CLOCK_OFFSET_REQUEST:
            lmp_response(connection, "12", LMP_CLOCK_OFFSET_RESPONSE,
                         (radio_clock_offset(connection->link) >> 1) & CLOCK_OFFSET_MASK);
            return true;
        case LMP_CLOCK_OFFSET_RESPONSE:
            lmp_emit_event(HCI_EVENT_CLOCK_OFFSET, "122", 0, connection->handle,
                           bt_load16(payload));
            return true;
        case LMP_VERSION_REQUEST:
            lmp_response(connection, "1122", LMP_VERSION_RESPONSE, hci_info.lmp_version,
                         hci_info.manufacturer, hci_info.lmp_subversion);
            return true;
        case LMP_VERSION_RESPONSE:
            lmp_emit_event(HCI_EVENT_REMOTE_VERSION, remote_version_fields, 0, connection->handle,
                           payload[0], bt_read16(payload, 1), bt_read16(payload, 3));
            return true;
        case LMP_FEATURES_REQUEST:
            memcpy(connection->features, payload, sizeof connection->features);
            lmp_response(connection, feature_fields, LMP_FEATURES_RESPONSE, hci_info.features[0]);
            return true;
        case LMP_FEATURES_RESPONSE:
            memcpy(connection->features, payload, sizeof connection->features);
            return true;
        case LMP_TIMING_REQUEST:
            lmp_response(connection, "111", LMP_TIMING_RESPONSE, classic_device.drift,
                         classic_device.jitter);
            return true;
        default:
            return false;
    }
}
