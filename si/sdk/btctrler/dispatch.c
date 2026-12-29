#include "sdk/btctrler/dispatch.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/controller.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_command.h"
#include "sdk/btctrler/le_link.h"
#include "sdk/btctrler/le_link_command.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/link_policy.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_handle.h"
#include "sdk/btctrler/transport.h"
#include "sdk/btctrler/vendor.h"
#include "kernel/assert.h"
#include <string.h>

/* What the handler of a group returns. */
enum { UNSUPPORTED = 0, HANDLED = 1, UNKNOWN_GROUP = 2 };

static int link_control(uint16_t opcode, uint8_t *parameters)
{
    /* LE and Classic links share these two commands. If both have the handle,
     * the status is that of the Classic link. */
    switch (opcode) {
        case HCI_DISCONNECT: {
            unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
            int status = HCI_UNKNOWN_CONNECTION;
            if (le_find(handle))
                status = le_link_control(opcode, parameters);
            if (lmp_by_handle(handle) || lmp_by_esco(handle)) {
                uint8_t error = classic_disconnect(handle, parameters[2]);
                status = error ? HCI_UNKNOWN_CONNECTION : HCI_SUCCESS;
            }
            HCI_COMMAND_STATUS(opcode, status);
            return HANDLED;
        }
        case HCI_READ_REMOTE_VERSION: {
            unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
            int status = HCI_SUCCESS;
            if (le_find(handle))
                status = le_link_control(opcode, parameters);
            if (lmp_by_handle(handle)) {
                lmp_read_version(handle);
                status = HCI_SUCCESS;
            }
            HCI_COMMAND_STATUS(opcode, status);
            return HANDLED;
        }
        default:
            return classic_link_control(opcode, parameters);
    }
}

static int dispatch_baseband(uint16_t opcode, uint8_t *parameters)
{
    switch (opcode) {
        case HCI_SET_EVENT_MASK:
            memcpy(hci_info.event_mask, parameters, sizeof hci_info.event_mask);
            break;
        case HCI_RESET_CONTROLLER:
            classic_reset();
            le_reset();
            break;
        default:
            return classic_baseband_command(opcode, parameters);
    }
    hci_command_complete(opcode, opcode_only, HCI_SUCCESS);
    return HANDLED;
}

static int information(uint16_t opcode, const uint8_t *parameters)
{
    switch (opcode) {
        case HCI_READ_LOCAL_VERSION:
            hci_command_complete(opcode, local_version_fields, HCI_SUCCESS, hci_info.hci_version,
                                 hci_info.hci_revision, hci_info.lmp_version, hci_info.manufacturer,
                                 hci_info.lmp_subversion);
            break;
        case HCI_READ_LOCAL_COMMANDS:
            hci_command_complete(opcode, "1c64", HCI_SUCCESS, hci_info.commands);
            break;
        case HCI_READ_LOCAL_FEATURES:
            hci_command_complete(opcode, "1c08", HCI_SUCCESS, hci_info.features[0]);
            break;
        case HCI_READ_LOCAL_EXTENDED_FEATURES: {
            unsigned page = parameters[0];
            hci_command_complete(opcode, feature_page_fields, HCI_SUCCESS, page, LAST_FEATURE_PAGE,
                                 hci_info.features[page]);
            break;
        }
        case HCI_READ_ADDRESS:
            bt_format_address(hci_info.address);
            hci_command_complete(opcode, "1A", HCI_SUCCESS, hci_info.address);
            break;
        default:
            return hci_read_buffers(opcode);
    }
    return HANDLED;
}

static int testing(uint16_t opcode)
{
    switch (opcode) {
        /* These get no answer. */
        case HCI_READ_LOOPBACK_MODE:
        case HCI_WRITE_LOOPBACK_MODE:
        case HCI_ENABLE_TEST_MODE:
        case HCI_ENABLE_AMP_REPORTS:
        case HCI_AMP_TEST_END:
        case HCI_AMP_TEST:
            return HANDLED;
        case HCI_WRITE_PAIRING_DEBUG_MODE:
            hci_command_complete(opcode, opcode_only, HCI_SUCCESS);
            return HANDLED;
        default:
            return UNSUPPORTED;
    }
}

typedef struct {
    uint8_t opcode[2], length;
    uint8_t parameters[];
} HciCommandPacket;

_Static_assert(offsetof(HciCommandPacket, parameters) == 3, "HCI command header");

static int dispatch(uint16_t opcode, HciCommandPacket *packet)
{
    switch (HCI_OPCODE_GROUP(opcode)) {
        case HCI_GROUP_LINK_CONTROL:
            return link_control(opcode, packet->parameters);
        case HCI_GROUP_LINK_POLICY:
            return classic_link_policy(opcode, packet->parameters);
        case HCI_GROUP_BASEBAND:
            return dispatch_baseband(opcode, packet->parameters);
        case HCI_GROUP_INFORMATION:
            return information(opcode, packet->parameters);
        case HCI_GROUP_STATUS:
            return hci_read_status(opcode, packet->parameters);
        case HCI_GROUP_TESTING:
            return testing(opcode);
        case HCI_GROUP_LE:
            return le_command(opcode, packet->parameters, packet->length);
        case HCI_GROUP_VENDOR: {
            int handled = vendor_command(opcode, packet->parameters, packet->length);
            return handled ? handled : classic_vendor_command(opcode, packet->parameters);
        }
        default:
            return UNKNOWN_GROUP;
    }
}

void controller_process(Worker *worker)
{
    HciRequest *request = packet_pop(hci_controller.commands);
    if (request) {
        HciCommandPacket *packet = (HciCommandPacket *)request->bytes;
        uint16_t opcode = packet->opcode[0] | packet->opcode[1] << 8;
        int result = dispatch(opcode, packet);
        BR23_ASSERT(result < UNKNOWN_GROUP);
        if (result == UNSUPPORTED)
            hci_command_complete(opcode, opcode_only, HCI_UNKNOWN_COMMAND);
        packet_release(request);
    }
    if (packet_pool_empty(hci_controller.commands)) {
        worker->delay = 0;
        worker->ready = 0;
    }
}
