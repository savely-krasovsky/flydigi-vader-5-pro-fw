#include "bluetooth/capabilities.h"
#include "bluetooth/bytes.h"
#include "bluetooth/controller_log.h"
#include "bluetooth/transport.h"
#include "reconstruction/literals.h"

static const char buffer_fields[] = "12122";

int hci_read_buffers(uint16_t opcode)
{
    enum { READ_BUFFER_SIZE = 0x1005 };
    if (opcode != READ_BUFFER_SIZE)
        return 0;

    enum { ACL_SIZE = 640, SCO_SIZE = 64, ACL_PACKETS = 10, SCO_PACKETS = 8 };
    HCI_LMP_INFO("HCI buffers: ACL %d bytes, SCO %d bytes, %d ACL packets, %d SCO packets",
                 ACL_SIZE, SCO_SIZE, ACL_PACKETS, SCO_PACKETS);
    hci_command_complete(opcode, buffer_fields, 0, ACL_SIZE, SCO_SIZE, ACL_PACKETS, SCO_PACKETS);
    return 1;
}

int hci_read_status(uint16_t opcode, const uint8_t *parameters)
{
    enum {
        READ_LINK_QUALITY = 0x1403,
        READ_RSSI = 0x1405,
        READ_AFH_MAP = 0x1406,
        READ_ENCRYPTION_KEY_SIZE = 0x1408
    };
    switch (opcode) {
        case READ_LINK_QUALITY:
            HCI_LMP_INFO("Read link quality");
            hci_command_complete(opcode, literals.status_fields, 0,
                                 bt_read16(parameters, 0) & HANDLE_MASK, 100);
            break;
        case READ_RSSI:
            HCI_LMP_INFO("Read RSSI");
            hci_command_complete(opcode, literals.status_fields, 0,
                                 bt_read16(parameters, 0) & HANDLE_MASK, 0);
            break;
        case READ_AFH_MAP:
            HCI_LMP_INFO("Read AFH channel map");
            break;
        case READ_ENCRYPTION_KEY_SIZE:
            HCI_LMP_INFO("Read encryption key size");
            break;
        default:
            return 0;
    }
    return 1;
}
