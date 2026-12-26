#include "bluetooth/capabilities.h"
#include "reconstruction/literals.h"
#include "bluetooth/bytes.h"
#include "bluetooth/transport.h"
#include <string.h>

enum { BLUETOOTH_5_1 = 10, JIELI = 0x05d6 };

HciInfo hci_info = {
    .hci_version = BLUETOOTH_5_1,
    .hci_revision = 0x3120,
    .lmp_version = BLUETOOTH_5_1,
    .lmp_subversion = 0x22bb,
    .manufacturer = JIELI,
    .commands =
        {
            0xff, 0xff, 0xff, 0x03, 0x80, 0xff, 0xff, 0xff, 0x3f, 0xff,
            0xff, 0x1f, 0xf2, 0x0f, 0xe8, 0xfe, 0x3f, 0xf7, 0x8d, 0xff,
            0x1c, 0,    0,    0,    0x7d, 0xf7, 0xff, 0xff, 0x7f,
        },
    .address = {0x57, 0x74, 0x78, 0xa2, 0x5a, 0xab},
    .features = {{0xbf, 0xfe, 0x8d, 0xfe, 0xc8, 0x2d, 0x79, 0x83}},
    .default_policy = 5,
    .encryption_required = 1,
};

void hci_init_version(void)
{
    hci_info.hci_version = BLUETOOTH_5_1;
    hci_info.lmp_version = BLUETOOTH_5_1;
}

void hci_set_address(const uint8_t address[6])
{
    memcpy(hci_info.address, address, sizeof hci_info.address);
    /* Repeated calls accumulate across addresses. */
    for (unsigned i = 0; i < sizeof hci_info.address; i++)
        hci_info.address_sum += hci_info.address[i];
}

static const char buffer_fields[] = "12122";

int hci_read_buffers(uint16_t opcode)
{
    enum { READ_BUFFER_SIZE = 0x1005 };
    if (opcode != READ_BUFFER_SIZE)
        return 0;
    hci_command_complete(opcode, buffer_fields, 0, 640, 64, 10, 8);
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
            hci_command_complete(opcode, literals.status_fields, 0,
                                 bt_read16(parameters, 0) & HANDLE_MASK, 100);
            break;
        case READ_RSSI:
            hci_command_complete(opcode, literals.status_fields, 0,
                                 bt_read16(parameters, 0) & HANDLE_MASK, 0);
            break;
        case READ_AFH_MAP:
        case READ_ENCRYPTION_KEY_SIZE:
            break;
        default:
            return 0;
    }
    return 1;
}
