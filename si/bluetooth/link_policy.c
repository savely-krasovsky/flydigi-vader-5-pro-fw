#include "bluetooth/link_policy.h"
#include "bluetooth/controller_log.h"
#include "reconstruction/catalog.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp.h"
#include "bluetooth/sniff.h"
#include "bluetooth/transport.h"
#include "system/assert.h"

enum { COMMAND_DISALLOWED = 12, ROLE_CHANGE = 18 };
enum {
    ENTER_SNIFF = 0x0803,
    EXIT_SNIFF = 0x0804,
    ENTER_PARK = 0x0805,
    EXIT_PARK = 0x0806,
    QOS_SETUP = 0x0807,
    ROLE_DISCOVERY = 0x0809,
    SWITCH_ROLE = 0x080b,
    READ_POLICY = 0x080c,
    WRITE_POLICY = 0x080d,
    READ_DEFAULT_POLICY = 0x080e,
    WRITE_DEFAULT_POLICY = 0x080f,
    FLOW_SPECIFICATION = 0x0810,
    SNIFF_SUBRATING = 0x0811
};

static void role_discovery(uint16_t handle)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (connection) {
        unsigned role = (connection->link->link_flags >> LINK_ROLE_SHIFT) & 1;
        hci_command_complete(ROLE_DISCOVERY, catalog.literals.status_fields, 0, handle, role);
    } else {
        hci_command_complete(ROLE_DISCOVERY, catalog.literals.status_fields, COMMAND_DISALLOWED,
                             handle, 0);
    }
}

static void read_policy(uint16_t handle)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (connection)
        hci_command_complete(READ_POLICY, catalog.literals.status_fields, 0, handle,
                             connection->policy);
    else
        hci_command_complete(READ_POLICY, catalog.literals.status_fields, COMMAND_DISALLOWED,
                             handle, 0);
}

static void write_policy(uint16_t handle, const uint8_t *parameters)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (connection) {
        connection->policy = bt_read16(parameters, 2);
        hci_command_complete(WRITE_POLICY, catalog.literals.byte_handle_fields, 0, handle);
    } else {
        hci_command_complete(WRITE_POLICY, catalog.literals.byte_handle_fields, COMMAND_DISALLOWED,
                             handle);
    }
}

static void switch_role(const uint8_t *address, uint8_t role)
{
    LmpConnection *connection = lmp_by_address(address);
    BR23_ASSERT(connection);
    HCI_COMMAND_STATUS(SWITCH_ROLE, 0);
    if (connection->role == role)
        lmp_emit_event(ROLE_CHANGE, catalog.literals.role_fields, 0, connection->link->address,
                       role);
    else
        connection->switch_role = 1;
}

int classic_link_policy(uint16_t opcode, uint8_t *parameters)
{
    LmpConnection *connection;
    unsigned handle;
    switch (opcode) {
        case ENTER_SNIFF:
            connection = lmp_by_handle(bt_read16(parameters, 0));
            if (connection) {
                HCI_COMMAND_STATUS(opcode, 0);
                sniff_request(connection, bt_read16(parameters, 2), bt_read16(parameters, 6),
                              bt_read16(parameters, 8));
            }
            return 1;
        case EXIT_SNIFF:
            connection = lmp_by_handle(bt_read16(parameters, 0));
            if (connection) {
                HCI_COMMAND_STATUS(opcode, 0);
                sniff_exit(connection);
            }
            return 1;
        case ENTER_PARK:
        case EXIT_PARK:
        case FLOW_SPECIFICATION:
        case SNIFF_SUBRATING:
            HCI_LMP_INFO("Unhandled link policy command %04x", opcode);
            return 1;
        case QOS_SETUP:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            HCI_COMMAND_STATUS(opcode, 0);
            /* This controller sends event code 1 for the QoS echo. */
            hci_event(1, catalog.qos_fields, 0, handle, parameters[2], parameters[3],
                      bt_read32(parameters, 4), bt_read32(parameters, 8), bt_read32(parameters, 12),
                      bt_read32(parameters, 16));
            return 1;
        case ROLE_DISCOVERY:
            role_discovery(bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case SWITCH_ROLE:
            switch_role(parameters, parameters[6]);
            return 1;
        case READ_POLICY:
            read_policy(bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case WRITE_POLICY:
            write_policy(bt_read16(parameters, 0) & HANDLE_MASK, parameters);
            return 1;
        case READ_DEFAULT_POLICY:
            hci_command_complete(opcode, catalog.literals.byte_word_fields, 0,
                                 classic_device.default_policy);
            return 1;
        case WRITE_DEFAULT_POLICY:
            classic_device.default_policy = bt_read16(parameters, 0);
            hci_command_complete(opcode, catalog.opcode_only, 0);
            return 1;
        default:
            return 0;
    }
}
