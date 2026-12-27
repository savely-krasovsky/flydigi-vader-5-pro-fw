#include "bluetooth/capabilities.h"
#include "reconstruction/catalog.h"
#include <string.h>

enum { BLUETOOTH_5_1 = 10, JIELI = 0x05d6 };

const char local_name_fields[] = "1C248";
const char local_version_fields[] = "112122";
const char feature_page_fields[] = "111c08";
const char qos_fields[] = "1H114444";

_Static_assert(sizeof local_name_fields == sizeof catalog.local_name_fields &&
                   sizeof local_version_fields == sizeof catalog.local_version_fields &&
                   sizeof feature_page_fields == sizeof catalog.feature_page_fields &&
                   sizeof qos_fields == sizeof catalog.qos_fields,
               "HCI event formats");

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
