#include "bt/gatt_database.h"
#include "btstack/gatt.h"
#include "btstack/product.h"

enum { COMPLETE_LOCAL_NAME = 0x09 };
static const uint8_t advertised_name[] = {1 + GAMEPAD_NAME_BYTES, COMPLETE_LOCAL_NAME,
                                          GAMEPAD_NAME};

static const uint8_t host_advertisement[] = {
    2, 1,    5,                      /* Limited discovery, no BR/EDR */
    3, 0x19, 0xc2, 3,                /* HID mouse appearance */
    5, 0x12, 9,    0,    9,    0,    /* Preferred connection interval */
    5, 2,    0x12, 0x18, 0x0f, 0x18, /* HID and battery services */
    2, 0x0a, 0                       /* TX power */
};

#define FALLBACK_NAME 'g', 'h', ' ', 'g', 'a', 'm', 'e', 'p', 'a', 'd', ' '
static const uint8_t fallback_name[] = {1 + sizeof((char[]){FALLBACK_NAME}), COMPLETE_LOCAL_NAME,
                                        FALLBACK_NAME};

_Static_assert(sizeof advertised_name == GAMEPAD_NAME_BYTES + 2 &&
                   sizeof advertised_name <= sizeof(AdvertisedName) &&
                   sizeof fallback_name <= sizeof(AdvertisedName),
               "GAP name length");
_Static_assert(sizeof host_advertisement <= 31, "LE advertising data");

const LeAdvertising le_advertising = {.data = host_advertisement,
                                      .data_size = sizeof host_advertisement,
                                      .name = advertised_name,
                                      .name_size = sizeof advertised_name,
                                      .fallback = fallback_name,
                                      .fallback_size = sizeof fallback_name};

/* Short discovery replies use the current bearer, even if it changed
 * while the host was processing this request. */
enum { WRITE = 8, NOTIFY = 16 };
// clang-format off
static ATT_REPLY(service_reply, ATT_READ_GROUP_REPLY, 6, GATT_GROUP(1, 7, GAP), GATT_GROUP(8, 11, GATT),
                 GATT_GROUP(12, 16, DEVICE_INFORMATION));
static ATT_REPLY(descriptor_reply, ATT_FIND_INFORMATION_REPLY, 1,
                 GATT_DESCRIPTOR(SERIAL_TX_CCCD, CLIENT_CONFIGURATION),
                 GATT_DESCRIPTOR(16, GATT_DECLARATION));
static ATT_REPLY(serial_tx_reply, ATT_READ_BY_TYPE_REPLY, 21, WORD(13), NOTIFY, WORD(14), SERIAL_UUID(3));
static ATT_REPLY(serial_rx_reply, ATT_READ_BY_TYPE_REPLY, 21, WORD(16), WRITE, WORD(17), SERIAL_UUID(2));
// clang-format on

void att_services(void)
{
    att_send_fixed(service_reply, sizeof service_reply);
}

void att_serial_characteristic(uint16_t start)
{
    if (start == SERIAL_SERVICE)
        att_send_fixed(serial_tx_reply, sizeof serial_tx_reply);
    else
        att_send_fixed(serial_rx_reply, sizeof serial_rx_reply);
}

void att_descriptors(uint16_t start)
{
    if (start == SERVICE_CHANGED_CCCD)
        att_descriptor(SERVICE_CHANGED_CCCD, CLIENT_CONFIGURATION);
    else
        att_send_fixed(descriptor_reply, sizeof descriptor_reply);
}
