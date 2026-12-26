#include "bluetooth/link_control.h"
#include "reconstruction/literals.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/sniff.h"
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

static inline void forward_request(LmpConnection *connection, const LmpRequest *request)
{
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    lmp_process(connection, NULL, request);
}

void lmp_address_request(const uint8_t *address, const LmpRequest *request)
{
    forward_request(lmp_by_address(address), request);
}

void lmp_handle_request(const uint8_t *parameters, const LmpRequest *request)
{
    unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
    forward_request(lmp_by_handle(handle), request);
}

static void read_features(uint16_t opcode, unsigned handle)
{
    if (!lmp_by_handle(handle)) {
        hci_command_status(opcode, UNKNOWN_CONNECTION);
        return;
    }
    hci_command_status(opcode, 0);
    LmpConnection *connection = lmp_by_handle(handle);
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if (opcode == 0x041b) {
        hci_event(REMOTE_FEATURES, remote_feature_fields, 0, handle, connection->features);
    } else {
        hci_event(EXTENDED_FEATURES, extended_features_fields, 0, handle, 1, 1,
                  connection->extended_features);
    }
}

static void read_clock_offset(uint16_t opcode, unsigned handle)
{
    hci_command_status(opcode, 0);
    LmpConnection *connection = lmp_by_handle(handle);
    if (!connection)
        return;
    if (connection->link->link_flags & 8) {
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
        case 0x0401: {
            hci_command_status(opcode, 0);
            uint32_t lap = bt_join24(parameters[0], parameters[1], parameters[2]);
            radio_start_inquiry((uint8_t *)&lap, parameters[3] * 1280, parameters[4]);
            return 1;
        }
        case 0x0402:
            hci_command_complete(opcode, opcode_only, 0);
            lmp_inquiry_complete();
            return 1;
        case 0x0405:
            hci_command_status(opcode, 0);
            lmp_page(false, parameters, parameters[8], 0);
            return 1;
        case 0x0409:
            hci_command_status(opcode, 0);
            request.option = parameters[6];
            lmp_address_request(parameters, &request);
            return 1;
        case 0x040b:
            memcpy(request.key, parameters + 6, sizeof request.key);
            break;
        case 0x040d:
            request.pin.length = parameters[6];
            memcpy(request.pin.data, parameters + 7, sizeof request.pin.data);
            break;
        case 0x040c:
        case 0x040e:
        case 0x042c:
            break;
        case 0x0411:
        case 0x0413:
            hci_command_status(opcode, 0);
            if (opcode == 0x0413)
                request.option = parameters[2];
            lmp_handle_request(parameters, &request);
            return 1;
        case 0x0419:
            hci_command_status(opcode, 0);
            lmp_remote_name(parameters, parameters[6]);
            return 1;
        case 0x041b:
        case 0x041c:
            read_features(opcode, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case 0x041f:
            read_clock_offset(opcode, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case 0x042b:
            request.io.capability = parameters[6];
            request.io.oob = parameters[7];
            request.io.authentication = parameters[8];
            break;
        case 0x042d:
        case 0x042e:
        case 0x042f:
        case 0x0c60:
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

void lmp_command(const uint32_t *arguments)
{
    uint8_t address[6];
    const uint8_t *parameters = (const uint8_t *)(arguments + 1);
    switch (arguments[0]) {
        case 0x0401:
            radio_start_inquiry(parameters, arguments[2] * 1280, arguments[3]);
            break;
        case 0x0402:
            lmp_inquiry_complete();
            break;
        case 0x0405:
            lmp_page(false, parameters, arguments[5], arguments[4]);
            break;
        case 0x0419:
            memcpy(address, parameters, sizeof address);
            lmp_remote_name(address, arguments[3]);
            break;
        case 0x0c1a:
            lmp_scan_enable(arguments[1]);
            break;
        case 0x0cfd:
            lmp_cancel_page();
            break;
        case 0x0cfe: {
            memcpy(address, parameters, sizeof address);
            LmpConnection *connection = lmp_by_address(address);
            if (connection)
                lmp_detach(connection, 0x13);
            break;
        }
    }
}

void lmp_connection_command(const uint32_t *arguments)
{
    LmpConnection *connection = (LmpConnection *)arguments[0];
    LmpRequest request;
    memcpy(&request, arguments + 1, sizeof request);
    switch (request.opcode) {
        case 0x0406:
            lmp_detach(connection, request.option);
            break;
        case 0x0803:
            sniff_request(connection, (uint16_t)request.sniff.maximum,
                          (uint16_t)request.sniff.attempts, (uint16_t)request.sniff.timeout);
            break;
        case 0x0804:
            sniff_exit(connection);
            break;
        case 0x080b:
            if (connection->role != request.option)
                connection->switch_role = 1;
            break;
        case 0x0c35:
            if (connection->pending_acl.next != &connection->pending_acl)
                lmp_resume_acl(connection);
            break;
        case 0x0cfc:
            if (connection)
                lmp_request(connection, literals.ll_vendor_fields, 252, 103,
                            (uint8_t)request.option);
            break;
    }
    lmp_process(connection, NULL, &request);
    lmp_release_connections();
}
