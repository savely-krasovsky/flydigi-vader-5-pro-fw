#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/controller_log.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/transport.h"
#include <string.h>

enum { BLUETOOTH_5_1 = 10, JIELI = 0x05d6 };
enum { DEFAULT_POLICY = LINK_POLICY_ROLE_SWITCH | LINK_POLICY_SNIFF };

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
    .default_policy = DEFAULT_POLICY,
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
    /* The sum is never reset, so that it covers all addresses so far. */
    for (unsigned i = 0; i < sizeof hci_info.address; i++)
        hci_info.address_sum += hci_info.address[i];
}

static const char buffer_fields[] = "12122";

int hci_read_buffers(uint16_t opcode)
{
    if (opcode != HCI_READ_BUFFER_SIZE)
        return 0;

    enum { ACL_SIZE = 640, SCO_SIZE = 64, ACL_PACKETS = 10, SCO_PACKETS = 8 };
    HCI_LMP_INFO("HCI buffers: ACL %d bytes, SCO %d bytes, %d ACL packets, %d SCO packets",
                 ACL_SIZE, SCO_SIZE, ACL_PACKETS, SCO_PACKETS);
    hci_command_complete(opcode, buffer_fields, 0, ACL_SIZE, SCO_SIZE, ACL_PACKETS, SCO_PACKETS);
    return 1;
}

int hci_read_status(uint16_t opcode, const uint8_t *parameters)
{
    enum { BEST_LINK_QUALITY = 100 };
    switch (opcode) {
        case HCI_READ_LINK_QUALITY:
            HCI_LMP_INFO("Read link quality");
            hci_command_complete(opcode, "1H1", 0, bt_read16(parameters, 0) & HANDLE_MASK,
                                 BEST_LINK_QUALITY);
            break;
        case HCI_READ_RSSI:
            HCI_LMP_INFO("Read RSSI");
            hci_command_complete(opcode, "1H1", 0, bt_read16(parameters, 0) & HANDLE_MASK, 0);
            break;
        case HCI_READ_AFH_MAP:
            HCI_LMP_INFO("Read AFH channel map");
            break;
        case HCI_READ_ENCRYPTION_KEY_SIZE:
            HCI_LMP_INFO("Read encryption key size");
            break;
        default:
            return 0;
    }
    return 1;
}
