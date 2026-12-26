#include "bluetooth/dispatch.h"
#include "bluetooth/le_worker.h"
#include "bluetooth/le_link_command.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller.h"
#include "bluetooth/le_command.h"
#include "bluetooth/le_link.h"
#include "bluetooth/lmp.h"
#include "bluetooth/link_control.h"
#include "bluetooth/link_policy.h"
#include "bluetooth/transport.h"
#include "bluetooth/vendor.h"
#include "system/fault.h"
#include <string.h>

enum {
    LINK_CONTROL = 1,
    LINK_POLICY = 2,
    BASEBAND = 3,
    INFORMATION = 4,
    STATUS = 5,
    TESTING = 6,
    LE = 8,
    VENDOR = 63
};

enum { SUCCESS = 0, UNKNOWN_COMMAND = 1, UNKNOWN_CONNECTION = 2 };
enum { COMMAND_STATUS = 15, COMMAND_CREDITS = 1 };
static const char command_status_fields[] = "112";
static const char local_version_fields[] = "112122";
static const char supported_command_fields[] = "1c64";
const char local_feature_fields[] = "1c08";
static const char feature_page_fields[] = "111c08";
const char local_address_fields[] = "1A";

void hci_command_status(uint16_t opcode, int status)
{
    hci_event(COMMAND_STATUS, command_status_fields, status, COMMAND_CREDITS, opcode);
}

static int link_control(uint16_t opcode, uint8_t *parameters)
{
    enum { DISCONNECT_LINK = 0x0406, READ_REMOTE_VERSION = 0x041d };
    if (opcode != DISCONNECT_LINK && opcode != READ_REMOTE_VERSION)
        return classic_link_control(opcode, parameters);

    /* These two commands have a shared opcode space. A BR/EDR match
     * supplies the final status even when the LE handler has run. */
    unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
    int status = opcode == DISCONNECT_LINK ? UNKNOWN_CONNECTION : SUCCESS;
    if (le_find(handle))
        status = le_link_control(opcode, parameters);
    if (opcode == DISCONNECT_LINK) {
        if (lmp_by_handle(handle) || lmp_by_esco(handle))
            status =
                (uint8_t)classic_disconnect(handle, parameters[2]) ? UNKNOWN_CONNECTION : SUCCESS;
    } else if (lmp_by_handle(handle)) {
        lmp_read_version(handle);
        status = SUCCESS;
    }
    hci_command_status(opcode, status);
    return 1;
}

static int dispatch_baseband(uint16_t opcode, uint8_t *parameters)
{
    switch (opcode) {
        case 0x0c01:
            memcpy(hci_info.event_mask, parameters, sizeof hci_info.event_mask);
            break;
        case 0x0c03:
            classic_reset();
            le_reset();
            break;
        default:
            return classic_baseband_command(opcode, parameters);
    }
    hci_command_complete(opcode, opcode_only, SUCCESS);
    return 1;
}

static int information(uint16_t opcode, const uint8_t *parameters)
{
    switch (opcode) {
        case 0x1001:
            hci_command_complete(opcode, local_version_fields, SUCCESS, hci_info.hci_version,
                                 hci_info.hci_revision, hci_info.lmp_version, hci_info.manufacturer,
                                 hci_info.lmp_subversion);
            break;
        case 0x1002:
            hci_command_complete(opcode, supported_command_fields, SUCCESS, hci_info.commands);
            break;
        case 0x1003:
            hci_command_complete(opcode, local_feature_fields, SUCCESS, hci_info.features[0]);
            break;
        case 0x1004: {
            unsigned page = parameters[0];
            hci_command_complete(opcode, feature_page_fields, SUCCESS, page, LAST_FEATURE_PAGE,
                                 hci_info.features[page]);
            break;
        }
        case 0x1009:
            bt_format_address(hci_info.address);
            hci_command_complete(opcode, local_address_fields, SUCCESS, hci_info.address);
            break;
        default:
            return hci_read_buffers(opcode);
    }
    return 1;
}

static int testing(uint16_t opcode)
{
    switch (opcode) {
        case 0x1801:
        case 0x1802:
        case 0x1803:
        case 0x1807:
        case 0x1808:
        case 0x1809:
            return 1;
        case 0x1804:
            hci_command_complete(opcode, opcode_only, SUCCESS);
            return 1;
        default:
            return 0;
    }
}

static int dispatch(uint16_t opcode, uint8_t *parameters, unsigned length)
{
    switch (opcode >> 10) {
        case LINK_CONTROL:
            return link_control(opcode, parameters);
        case LINK_POLICY:
            return classic_link_policy(opcode, parameters);
        case BASEBAND:
            return dispatch_baseband(opcode, parameters);
        case INFORMATION:
            return information(opcode, parameters);
        case STATUS:
            return hci_read_status(opcode, parameters);
        case TESTING:
            return testing(opcode);
        case LE:
            return le_command(opcode, parameters, length);
        case VENDOR: {
            int handled = vendor_command(opcode, parameters, length);
            return handled ? handled : classic_vendor_command(opcode, parameters);
        }
        default:
            return 2;
    }
}

void controller_process(Worker *worker)
{
    HciRequest *request = packet_pop(hci_controller.commands);
    if (request) {
        uint8_t *packet = request->bytes;
        uint16_t opcode = packet[0] | packet[1] << 8;
        int result = dispatch(opcode, packet + 3, packet[2]);
        if (result >= 2) {
            cpu_assert_debug();
            for (;;) {
            }
        }
        if (!result)
            hci_command_complete(opcode, opcode_only, UNKNOWN_COMMAND);
        packet_release(request);
    }
    if (packet_pool_empty(hci_controller.commands)) {
        worker->delay = 0;
        worker->ready = 0;
    }
}
