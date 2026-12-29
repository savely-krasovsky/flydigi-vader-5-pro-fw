#include "sdk/btctrler/link_policy.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/classic_device.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/controller_log.h"
#include "include_lib/btctrler/controller_port.h"
#include "sdk/btctrler/dispatch.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_command.h"
#include "sdk/btctrler/lmp_handle.h"
#include "sdk/btctrler/sniff.h"
#include "sdk/btctrler/sniff_cycle.h"
#include "sdk/btctrler/transport.h"
#include "kernel/assert.h"

static void role_discovery(uint16_t handle)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (connection) {
        unsigned role = (connection->link->link_flags >> LINK_ROLE_SHIFT) & 1;
        hci_command_complete(HCI_ROLE_DISCOVERY, "1H1", 0, handle, role);
    } else {
        hci_command_complete(HCI_ROLE_DISCOVERY, "1H1", HCI_COMMAND_DISALLOWED, handle, 0);
    }
}

static void read_policy(uint16_t handle)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (connection)
        hci_command_complete(HCI_READ_LINK_POLICY, "1H1", 0, handle, connection->policy);
    else
        hci_command_complete(HCI_READ_LINK_POLICY, "1H1", HCI_COMMAND_DISALLOWED, handle, 0);
}

static void write_policy(uint16_t handle, const uint8_t *parameters)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (connection) {
        connection->policy = bt_read16(parameters, 2);
        hci_command_complete(HCI_WRITE_LINK_POLICY, "1H", 0, handle);
    } else {
        hci_command_complete(HCI_WRITE_LINK_POLICY, "1H", HCI_COMMAND_DISALLOWED, handle);
    }
}

static void switch_role(const uint8_t *address, uint8_t role)
{
    LmpConnection *connection = lmp_by_address(address);
    BR23_ASSERT(connection);
    HCI_COMMAND_STATUS(HCI_SWITCH_ROLE, 0);
    if (connection->role == role)
        lmp_emit_event(HCI_EVENT_ROLE_CHANGE, "1A1", 0, connection->link->address, role);
    else
        connection->switch_role = 1;
}

int classic_link_policy(uint16_t opcode, uint8_t *parameters)
{
    LmpConnection *connection;
    unsigned handle;
    switch (opcode) {
        case HCI_SNIFF_MODE:
            connection = lmp_by_handle(bt_read16(parameters, 0));
            if (connection) {
                HCI_COMMAND_STATUS(opcode, 0);
                sniff_request(connection, bt_read16(parameters, 2), bt_read16(parameters, 6),
                              bt_read16(parameters, 8));
            }
            return 1;
        case HCI_EXIT_SNIFF:
            connection = lmp_by_handle(bt_read16(parameters, 0));
            if (connection) {
                HCI_COMMAND_STATUS(opcode, 0);
                sniff_exit(connection);
            }
            return 1;
        case HCI_PARK_MODE:
        case HCI_EXIT_PARK:
        case HCI_FLOW_SPECIFICATION:
        case HCI_SNIFF_SUBRATING:
            HCI_LMP_INFO("Unhandled link policy command %04x", opcode);
            return 1;
        case HCI_QOS_SETUP:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            HCI_COMMAND_STATUS(opcode, 0);
            /* The factory sends the code of Inquiry Complete, not 0x0d of QoS Setup Complete. */
            hci_event(HCI_EVENT_INQUIRY_COMPLETE, qos_fields, 0, handle, parameters[2],
                      parameters[3], bt_read32(parameters, 4), bt_read32(parameters, 8),
                      bt_read32(parameters, 12), bt_read32(parameters, 16));
            return 1;
        case HCI_ROLE_DISCOVERY:
            role_discovery(bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case HCI_SWITCH_ROLE:
            switch_role(parameters, parameters[6]);
            return 1;
        case HCI_READ_LINK_POLICY:
            read_policy(bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case HCI_WRITE_LINK_POLICY:
            write_policy(bt_read16(parameters, 0) & HANDLE_MASK, parameters);
            return 1;
        case HCI_READ_DEFAULT_POLICY:
            hci_command_complete(opcode, "12", 0, classic_device.default_policy);
            return 1;
        case HCI_WRITE_DEFAULT_POLICY:
            classic_device.default_policy = bt_read16(parameters, 0);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        default:
            return 0;
    }
}
