#include "bluetooth/link_control.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/inquiry.h"
#include "bluetooth/lmp.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/transport.h"
#include "reconstruction/catalog.h"
#include "system/fault.h"
#include <string.h>

enum {
    INQUIRY_COMPLETE = 1,
    REMOTE_FEATURES = 11,
    CLOCK_OFFSET = 28,
    EXTENDED_FEATURES = 35,
    UNKNOWN_CONNECTION = 2,
    CLOCK_OFFSET_REQUEST = 5,
};

#pragma code_seg(".text.classic_lmp_code.link")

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
        lmp_emit_event(CLOCK_OFFSET, catalog.literals.byte_two_words, 0, handle, offset);
    } else {
        lmp_request(connection, catalog.opcode_only, CLOCK_OFFSET_REQUEST << 1);
    }
}

int classic_link_control(uint16_t opcode, uint8_t *parameters)
{
    LmpRequest request;
    switch (opcode) {
        case HCI_INQUIRY: {
            /* Keep the inquiry arguments live in the BR23 saved register
             * across the status callback. Sample the LAP after it returns. */
            register uint8_t *inquiry __asm__("r4") = parameters;
            __asm__ volatile("" : : "r"(inquiry));
            HCI_COMMAND_STATUS(opcode, 0);
            uint32_t lap = bt_read24(inquiry, 0);
            radio_start_inquiry((uint8_t *)&lap, inquiry[3] * 1280, inquiry[4]);
            return 1;
        }
        case HCI_INQUIRY_CANCEL:
            hci_command_complete(opcode, catalog.opcode_only, 0);
            inquiry_cancel();
            hci_event(INQUIRY_COMPLETE, catalog.opcode_only, 0);
            return 1;
        case HCI_CREATE_CONNECTION:
            HCI_COMMAND_STATUS(opcode, 0);
            lmp_page(false, parameters, parameters[8], 0);
            return 1;
        case HCI_ACCEPT_CONNECTION:
            HCI_COMMAND_STATUS(opcode, 0);
            request.opcode = opcode;
            request.option = parameters[6];
            lmp_address_request(parameters, &request);
            return 1;
        /* Copy both positive replies before acknowledging them to the host.
         * The address request uses the saved payload after the callback. */
        case HCI_LINK_KEY_REPLY:
            request.opcode = opcode;
            memcpy(request.key, parameters + 6, sizeof request.key);
            hci_command_complete(opcode, catalog.literals.local_address_fields, 0, parameters);
            lmp_address_request(parameters, &request);
            return 1;
        case HCI_PIN_REPLY:
            request.opcode = opcode;
            request.pin.length = parameters[6];
            memcpy(request.pin.data, parameters + 7, sizeof request.pin.data);
            hci_command_complete(opcode, catalog.literals.local_address_fields, 0, parameters);
            lmp_address_request(parameters, &request);
            return 1;
        case HCI_LINK_KEY_NEGATIVE_REPLY:
        case HCI_PIN_REJECT:
        case HCI_USER_CONFIRMATION_REPLY:
            request.opcode = opcode;
            break;
        case HCI_AUTHENTICATION_REQUESTED:
            HCI_COMMAND_STATUS(opcode, 0);
            request.opcode = opcode;
            lmp_handle_request(parameters, &request);
            return 1;
        case HCI_SET_CONNECTION_ENCRYPTION:
            HCI_COMMAND_STATUS(opcode, 0);
            request.opcode = opcode;
            request.option = parameters[2];
            lmp_handle_request(parameters, &request);
            return 1;
        case HCI_REMOTE_NAME_REQUEST:
            HCI_COMMAND_STATUS(opcode, 0);
            lmp_remote_name(parameters, parameters[6]);
            return 1;
        /* A status callback can change the active connection. Both queries
         * resolve the handle again before taking the feature page. */
        case HCI_READ_REMOTE_FEATURES: {
            unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
            if (!lmp_by_handle(handle)) {
                HCI_COMMAND_STATUS(opcode, UNKNOWN_CONNECTION);
                return 1;
            }
            HCI_COMMAND_STATUS(opcode, 0);
            LmpConnection *connection = lmp_by_handle(handle);
            if (!connection)
                cpu_assert_debug();
            hci_event(REMOTE_FEATURES, catalog.remote_feature_fields, 0, handle,
                      connection->features);
            return 1;
        }
        case HCI_READ_REMOTE_EXTENDED_FEATURES: {
            unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
            if (!lmp_by_handle(handle)) {
                HCI_COMMAND_STATUS(opcode, UNKNOWN_CONNECTION);
                return 1;
            }
            HCI_COMMAND_STATUS(opcode, 0);
            LmpConnection *connection = lmp_by_handle(handle);
            if (!connection)
                cpu_assert_debug();
            hci_event(EXTENDED_FEATURES, catalog.extended_features_fields, 0, handle, 1, 1,
                      connection->extended_features);
            return 1;
        }
        case HCI_READ_CLOCK_OFFSET:
            read_clock_offset(opcode, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case HCI_IO_CAPABILITY_REPLY:
            request.opcode = opcode;
            request.io.capability = parameters[6];
            request.io.oob = parameters[7];
            request.io.authentication = parameters[8];
            break;
        /* These replies supply only an opcode. The remaining bytes in
         * the request frame keep their previous contents. */
        case HCI_SEND_KEYPRESS_NOTIFICATION:
        case HCI_USER_PASSKEY_REPLY:
        case HCI_USER_CONFIRMATION_NEGATIVE_REPLY:
        case HCI_USER_PASSKEY_NEGATIVE_REPLY:
            request.opcode = opcode;
            lmp_address_request(parameters, &request);
            hci_command_complete(opcode, catalog.literals.local_address_fields, 0, parameters);
            return 1;
        default:
            return 0;
    }
    hci_command_complete(opcode, catalog.literals.local_address_fields, 0, parameters);
    lmp_address_request(parameters, &request);
    return 1;
}
