#include "bluetooth/link_control.h"
#include "reconstruction/literals.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/format.h"
#include "bluetooth/inquiry_event.h"
#include "bluetooth/lmp.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include <string.h>

enum {
    REMOTE_FEATURES = 11,
    CLOCK_OFFSET = 28,
    EXTENDED_FEATURES = 35,
    UNKNOWN_CONNECTION = 2,
    CLOCK_OFFSET_REQUEST = 5,
};

static const char extended_features_fields[] = "1H11c08";

static void read_features(uint16_t opcode, unsigned handle)
{
    if (!lmp_by_handle(handle)) {
        HCI_COMMAND_STATUS(opcode, UNKNOWN_CONNECTION);
        return;
    }
    HCI_COMMAND_STATUS(opcode, 0);
    LmpConnection *connection = lmp_by_handle(handle);
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if (opcode == HCI_READ_REMOTE_FEATURES) {
        hci_event(REMOTE_FEATURES, remote_feature_fields, 0, handle, connection->features);
    } else {
        hci_event(EXTENDED_FEATURES, extended_features_fields, 0, handle, 1, 1,
                  connection->extended_features);
    }
}

static void read_clock_offset(uint16_t opcode, unsigned handle)
{
    HCI_COMMAND_STATUS(opcode, 0);
    LmpConnection *connection = lmp_by_handle(handle);
    if (!connection)
        return;
    if (connection->link->link_flags & LINK_SLAVE) {
        RadioFrame *frame = connection->link->frame;
        uint32_t offset = (uint32_t)frame->clock_offset_high << 16;
        offset |= frame->clock_offset_low;
        lmp_emit_event(CLOCK_OFFSET, literals.byte_two_words, 0, handle, offset);
    } else {
        lmp_request(connection, opcode_only, CLOCK_OFFSET_REQUEST << 1);
    }
}

int classic_link_control(uint16_t opcode, uint8_t *parameters)
{
    LmpRequest request = {.opcode = opcode};
    switch (opcode) {
        case HCI_INQUIRY: {
            HCI_COMMAND_STATUS(opcode, 0);
            uint32_t lap = bt_read24(parameters, 0);
            radio_start_inquiry((uint8_t *)&lap, parameters[3] * 1280, parameters[4]);
            return 1;
        }
        case HCI_INQUIRY_CANCEL:
            hci_command_complete(opcode, opcode_only, 0);
            lmp_inquiry_complete();
            return 1;
        case HCI_CREATE_CONNECTION:
            HCI_COMMAND_STATUS(opcode, 0);
            lmp_page(false, parameters, parameters[8], 0);
            return 1;
        case HCI_ACCEPT_CONNECTION:
            HCI_COMMAND_STATUS(opcode, 0);
            request.option = parameters[6];
            lmp_address_request(parameters, &request);
            return 1;
        case HCI_LINK_KEY_REPLY:
            memcpy(request.key, parameters + 6, sizeof request.key);
            break;
        case HCI_PIN_REPLY:
            request.pin.length = parameters[6];
            memcpy(request.pin.data, parameters + 7, sizeof request.pin.data);
            break;
        case HCI_LINK_KEY_NEGATIVE_REPLY:
        case HCI_PIN_REJECT:
        case HCI_USER_CONFIRMATION_REPLY:
            break;
        case HCI_AUTHENTICATION_REQUESTED:
        case HCI_SET_CONNECTION_ENCRYPTION:
            HCI_COMMAND_STATUS(opcode, 0);
            if (opcode == HCI_SET_CONNECTION_ENCRYPTION)
                request.option = parameters[2];
            lmp_handle_request(parameters, &request);
            return 1;
        case HCI_REMOTE_NAME_REQUEST:
            HCI_COMMAND_STATUS(opcode, 0);
            lmp_remote_name(parameters, parameters[6]);
            return 1;
        case HCI_READ_REMOTE_FEATURES:
        case HCI_READ_REMOTE_EXTENDED_FEATURES:
            read_features(opcode, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case HCI_READ_CLOCK_OFFSET:
            read_clock_offset(opcode, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case HCI_IO_CAPABILITY_REPLY:
            request.io.capability = parameters[6];
            request.io.oob = parameters[7];
            request.io.authentication = parameters[8];
            break;
        case HCI_USER_CONFIRMATION_NEGATIVE_REPLY:
        case HCI_USER_PASSKEY_REPLY:
        case HCI_USER_PASSKEY_NEGATIVE_REPLY:
        case HCI_SEND_KEYPRESS_NOTIFICATION:
            lmp_address_request(parameters, &request);
            hci_command_complete(opcode, literals.local_address_fields, 0, parameters);
            return 1;
        default:
            return 0;
    }
    hci_command_complete(opcode, literals.local_address_fields, 0, parameters);
    lmp_address_request(parameters, &request);
    return 1;
}
