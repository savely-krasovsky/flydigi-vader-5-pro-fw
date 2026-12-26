#include "bluetooth/link_policy.h"
#include "reconstruction/literals.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp.h"
#include "bluetooth/sniff.h"
#include "bluetooth/transport.h"
#include "system/fault.h"

enum { COMMAND_DISALLOWED = 12, ROLE_CHANGE = 18 };
static const char qos_fields[] = "1H114444";

static void switch_role(const uint8_t *address, uint8_t role)
{
    LmpConnection *connection = lmp_by_address(address);
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    hci_command_status(0x080b, 0);
    if (connection->role == role)
        lmp_emit_event(ROLE_CHANGE, literals.role_fields, 0, connection->link->address, role);
    else
        connection->switch_role = 1;
}

int classic_link_policy(uint16_t opcode, uint8_t *parameters)
{
    LmpConnection *connection;
    unsigned handle;
    switch (opcode) {
        case 0x0803:
        case 0x0804:
            connection = lmp_by_handle(bt_read16(parameters, 0));
            if (connection) {
                hci_command_status(opcode, 0);
                if (opcode == 0x0803)
                    sniff_request(connection, bt_read16(parameters, 2), bt_read16(parameters, 6),
                                  bt_read16(parameters, 8));
                else
                    sniff_exit(connection);
            }
            return 1;
        case 0x0805:
        case 0x0806:
        case 0x0810:
        case 0x0811:
            return 1;
        case 0x0807:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            hci_command_status(opcode, 0);
            hci_event(1, qos_fields, 0, handle, parameters[2], parameters[3],
                      bt_read32(parameters, 4), bt_read32(parameters, 8), bt_read32(parameters, 12),
                      bt_read32(parameters, 16));
            return 1;
        case 0x0809:
        case 0x080c:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            connection = lmp_by_handle(handle);
            if (!connection) {
                hci_command_complete(opcode, literals.status_fields, COMMAND_DISALLOWED, handle, 0);
            } else {
                unsigned value =
                    opcode == 0x0809 ? (connection->link->link_flags >> 3) & 1 : connection->policy;
                hci_command_complete(opcode, literals.status_fields, 0, handle, value);
            }
            return 1;
        case 0x080b:
            switch_role(parameters, parameters[6]);
            return 1;
        case 0x080d:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            connection = lmp_by_handle(handle);
            if (connection)
                connection->policy = bt_read16(parameters, 2);
            hci_command_complete(opcode, literals.byte_handle_fields,
                                 connection ? 0 : COMMAND_DISALLOWED, handle);
            return 1;
        case 0x080e:
            hci_command_complete(opcode, literals.byte_word_fields, 0,
                                 classic_device.default_policy);
            return 1;
        case 0x080f:
            classic_device.default_policy = bt_read16(parameters, 0);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        default:
            return 0;
    }
}
