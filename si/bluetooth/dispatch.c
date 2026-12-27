#include "bluetooth/dispatch.h"
#include "reconstruction/catalog.h"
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

static int link_control(uint16_t opcode, uint8_t *parameters)
{
    enum { DISCONNECT_LINK = 0x0406, READ_REMOTE_VERSION = 0x041d };
    /* LE and BR/EDR share these two opcodes. A BR/EDR match supplies
     * the final status even when the LE handler has run. */
    switch (opcode) {
        case DISCONNECT_LINK: {
            unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
            int status = UNKNOWN_CONNECTION;
            if (le_find(handle))
                status = le_link_control(opcode, parameters);
            if (lmp_by_handle(handle) || lmp_by_esco(handle)) {
                uint8_t error = classic_disconnect(handle, parameters[2]);
                status = error ? UNKNOWN_CONNECTION : SUCCESS;
            }
            HCI_COMMAND_STATUS(opcode, status);
            return 1;
        }
        case READ_REMOTE_VERSION: {
            unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
            int status = SUCCESS;
            if (le_find(handle))
                status = le_link_control(opcode, parameters);
            if (lmp_by_handle(handle)) {
                lmp_read_version(handle);
                status = SUCCESS;
            }
            HCI_COMMAND_STATUS(opcode, status);
            return 1;
        }
        default:
            return classic_link_control(opcode, parameters);
    }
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
    hci_command_complete(opcode, catalog.opcode_only, SUCCESS);
    return 1;
}

static int information(uint16_t opcode, const uint8_t *parameters)
{
    switch (opcode) {
        case 0x1001:
            hci_command_complete(opcode, catalog.local_version_fields, SUCCESS,
                                 hci_info.hci_version, hci_info.hci_revision, hci_info.lmp_version,
                                 hci_info.manufacturer, hci_info.lmp_subversion);
            break;
        case 0x1002:
            hci_command_complete(opcode, catalog.literals.supported_command_fields, SUCCESS,
                                 hci_info.commands);
            break;
        case 0x1003:
            hci_command_complete(opcode, catalog.literals.local_feature_fields, SUCCESS,
                                 hci_info.features[0]);
            break;
        case 0x1004: {
            unsigned page = parameters[0];
            hci_command_complete(opcode, catalog.feature_page_fields, SUCCESS, page,
                                 LAST_FEATURE_PAGE, hci_info.features[page]);
            break;
        }
        case 0x1009:
            bt_format_address(hci_info.address);
            hci_command_complete(opcode, catalog.literals.local_address_fields, SUCCESS,
                                 hci_info.address);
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
            hci_command_complete(opcode, catalog.opcode_only, SUCCESS);
            return 1;
        default:
            return 0;
    }
}

typedef struct {
    uint8_t opcode[2], length;
    uint8_t parameters[];
} HciCommandPacket;

_Static_assert(offsetof(HciCommandPacket, parameters) == 3, "HCI command header");

static int dispatch(uint16_t opcode, HciCommandPacket *packet)
{
    switch (opcode >> 10) {
        case LINK_CONTROL:
            return link_control(opcode, packet->parameters);
        case LINK_POLICY:
            return classic_link_policy(opcode, packet->parameters);
        case BASEBAND:
            return dispatch_baseband(opcode, packet->parameters);
        case INFORMATION:
            return information(opcode, packet->parameters);
        case STATUS:
            return hci_read_status(opcode, packet->parameters);
        case TESTING:
            return testing(opcode);
        case LE:
            return le_command(opcode, packet->parameters, packet->length);
        case VENDOR: {
            int handled = vendor_command(opcode, packet->parameters, packet->length);
            return handled ? handled : classic_vendor_command(opcode, packet->parameters);
        }
        default:
            return 2;
    }
}

void controller_process(Worker *worker)
{
    HciRequest *request = packet_pop(hci_controller.commands);
    if (request) {
        HciCommandPacket *packet = (HciCommandPacket *)request->bytes;
        uint16_t opcode = packet->opcode[0] | packet->opcode[1] << 8;
        int result = dispatch(opcode, packet);
        if (result >= 2)
            cpu_assert_debug();
        if (!result)
            hci_command_complete(opcode, catalog.opcode_only, UNKNOWN_COMMAND);
        packet_release(request);
    }
    if (packet_pool_empty(hci_controller.commands)) {
        worker->delay = 0;
        worker->ready = 0;
    }
}
