#include "apps/gamepad/bt/gatt_database.h"
#include "base/hid_items.h"
#include "include_lib/btstack/gatt.h"
#include "include_lib/btstack/le_packet.h"
#include "include_lib/btstack/product.h"

/* The advertising data and the GAP attribute carry the same bytes, without
 * a terminator. Each length includes the field preceding the name. */
#define GAMEPAD_NAME                                                                               \
    'F', 'l', 'y', 'd', 'i', 'g', 'i', ' ', 'V', 'a', 'd', 'e', 'r', ' ', '5', ' ', 'P', 'r', 'o'
enum { NAME_BYTES = sizeof((char[]){GAMEPAD_NAME}), COMPLETE_LOCAL_NAME = 0x09 };
static const uint8_t advertised_name[] = {1 + NAME_BYTES, COMPLETE_LOCAL_NAME, GAMEPAD_NAME};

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

_Static_assert(sizeof advertised_name == NAME_BYTES + 2 &&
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

#define GROUP(first, last, uuid) WORD(first), WORD(last), WORD(uuid)
#define CHARACTERISTIC(handle, properties, uuid)                                                   \
    WORD(handle), properties, WORD((handle) + 1), WORD(uuid)
#define DESCRIPTOR(handle, uuid) WORD(handle), WORD(uuid)
#define IMAGE_UUID(id)           0, 0, 0, 0, 0, 0, 0, 0xb0, 0, 0x40, 0x51, 4, id, 0xff, 0, 0xf0
#define GAMEPAD_UUID(id)                                                                           \
    0xab, 0x89, 0x67, 0x45, 0x23, 1, 0x88, 0x88, 0x66, 0x66, 0x11, 0x11, id, 0, 0x68, 0x91
#define PROFILE_UUID(id) 0x12, id, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0

/* Short discovery replies use the current bearer, even if it changed
 * while the host was processing this request. */
enum { WRITE = 8, NOTIFY = 16 };
// clang-format off
static ATT_REPLY(service_reply, ATT_READ_GROUP_REPLY, 6, GROUP(1, 7, GAP), GROUP(8, 11, GATT),
                 GROUP(12, 16, DEVICE_INFORMATION));
static ATT_REPLY(descriptor_reply, ATT_FIND_INFORMATION_REPLY, 1,
                 DESCRIPTOR(SERIAL_TX_CCCD, CLIENT_CONFIGURATION), DESCRIPTOR(16, GATT_DECLARATION));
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

// clang-format off
ATT_REPLY(found_gatt, ATT_FIND_BY_TYPE_REPLY, WORD(8), WORD(11));
ATT_REPLY(found_gap, ATT_FIND_BY_TYPE_REPLY, WORD(1), WORD(7));
ATT_REPLY(service_missing, ATT_ERROR, ATT_FIND_BY_TYPE, WORD(50), NOT_FOUND);
ATT_REPLY(service_range_missing, ATT_ERROR, ATT_FIND_BY_TYPE, WORD(12), NOT_FOUND);
ATT_REPLY(serial_groups, ATT_READ_GROUP_REPLY, 6, GROUP(1, 7, GAP), GROUP(8, 11, GATT));
ATT_REPLY(hid_group, ATT_READ_GROUP_REPLY, 6, GROUP(17, 33, HID));
ATT_REPLY(touch_group, ATT_READ_GROUP_REPLY, 6, GROUP(22, 40, HID));
ATT_REPLY(battery_group, ATT_READ_GROUP_REPLY, 6, GROUP(47, 50, BATTERY));
ATT_REPLY(uart_group, ATT_READ_GROUP_REPLY, 20, WORD(34), WORD(41), SERIAL_UUID(1));
ATT_REPLY(profile_group, ATT_READ_GROUP_REPLY, 20, WORD(42), WORD(46), PROFILE_UUID(0x19));
ATT_REPLY(image_group, ATT_READ_GROUP_REPLY, 20, WORD(41), WORD(49), IMAGE_UUID(0xc0));
ATT_REPLY(serial_group, ATT_READ_GROUP_REPLY, 20, WORD(12), WORD(LAST_HANDLE), SERIAL_UUID(1));

ATT_REPLY(battery_include, ATT_READ_BY_TYPE_REPLY, 8, WORD(16), GROUP(41, 44, BATTERY));
ATT_REPLY(product_id, ATT_READ_BY_TYPE_REPLY, 9, WORD(16), 1, WORD(0xd7d7), WORD(0x41), WORD(0x101));
ATT_REPLY(device_name, ATT_READ_BY_TYPE_REPLY, 2 + NAME_BYTES, WORD(3), GAMEPAD_NAME);
ATT_REPLY(gap_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(2, 10, DEVICE_NAME),
          CHARACTERISTIC(4, 2, APPEARANCE), CHARACTERISTIC(6, 2, PREFERRED_PARAMETERS));
ATT_REPLY(gatt_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(9, 0x20, SERVICE_CHANGED));
ATT_REPLY(device_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(10, 2, MANUFACTURER_NAME),
          CHARACTERISTIC(12, 2, FIRMWARE_REVISION), CHARACTERISTIC(14, 2, PNP_ID));
ATT_REPLY(version_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(13, 2, FIRMWARE_REVISION),
          CHARACTERISTIC(15, 2, PNP_ID));
ATT_REPLY(input_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(18, 2, HID_INFORMATION),
          CHARACTERISTIC(20, 2, REPORT_MAP), CHARACTERISTIC(22, 0x12, REPORT));
ATT_REPLY(output_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(26, 14, REPORT),
          CHARACTERISTIC(30, 4, HID_CONTROL_POINT), CHARACTERISTIC(32, 6, PROTOCOL_MODE));
ATT_REPLY(touch_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(23, 2, HID_INFORMATION),
          CHARACTERISTIC(25, 4, HID_CONTROL_POINT), CHARACTERISTIC(27, 2, REPORT_MAP),
          CHARACTERISTIC(29, 0x1a, REPORT), CHARACTERISTIC(33, 0x1a, REPORT),
          CHARACTERISTIC(37, 0x1a, REPORT));
ATT_REPLY(battery_value, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(48, 0x12, BATTERY_LEVEL));
ATT_REPLY(uart_rx, ATT_READ_BY_TYPE_REPLY, 21, WORD(35), 8, WORD(36), SERIAL_UUID(2));
ATT_REPLY(uart_tx, ATT_READ_BY_TYPE_REPLY, 21, WORD(38), 16, WORD(39), SERIAL_UUID(3));
ATT_REPLY(profile_value, ATT_READ_BY_TYPE_REPLY, 21, WORD(43), 0x16, WORD(44), PROFILE_UUID(0x2b));
ATT_REPLY(image_values, ATT_READ_BY_TYPE_REPLY, 21, WORD(42), 0x1c, WORD(43), IMAGE_UUID(0xc1),
          WORD(46), 0x1c, WORD(47), IMAGE_UUID(0xc2));
ATT_REPLY(gamepad_values, ATT_READ_BY_TYPE_REPLY, 21, WORD(17), 4, WORD(18), GAMEPAD_UUID(2),
          WORD(19), 0x12, WORD(20), GAMEPAD_UUID(3));

_Static_assert(sizeof touch_values == ATT_TEMPLATE_CAPACITY &&
                   sizeof image_values == ATT_TEMPLATE_CAPACITY &&
                   sizeof gamepad_values == ATT_TEMPLATE_CAPACITY,
               "Maximum ATT characteristic lists");

#define PAIR(name, first, uuid1, uuid2) ATT_REPLY(name, ATT_FIND_INFORMATION_REPLY, 1, \
                     DESCRIPTOR(first, uuid1), DESCRIPTOR((first)+1, uuid2))
ATT_REPLY(gamepad_configuration, ATT_FIND_INFORMATION_REPLY, 1, DESCRIPTOR(21, CLIENT_CONFIGURATION));
PAIR(service_descriptors, 10, 0x0a05, CLIENT_CONFIGURATION);
PAIR(gamepad_descriptors, 19, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(input_descriptors, 24, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(output_descriptors, 28, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(first_contact_descriptors, 31, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(second_contact_descriptors, 32, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(third_contact_descriptors, 35, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(uart_descriptors, 39, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(serial_descriptors, 40, USER_DESCRIPTION, CLIENT_CONFIGURATION);
PAIR(identify_descriptors, 44, CLIENT_CONFIGURATION, USER_DESCRIPTION);
PAIR(profile_descriptors, 45, CLIENT_CONFIGURATION, USER_DESCRIPTION);
PAIR(block_descriptors, 48, CLIENT_CONFIGURATION, USER_DESCRIPTION);
// clang-format on

enum {
    DIGITIZERS = 13,
    TOUCH_SCREEN = 4,
    FINGER = 0x22,
    TIP = 0x42,
    IN_RANGE = 0x32,
    CONTACT_ID = 0x51,
    CONTACT_COUNT = 0x54,
    CONTACT_LIMIT = 0x55
};

#define CONTACT_FLAGS                                                                              \
    USAGE(TIP), LOGICAL(0, 1), BITS(1, 1), INPUT(VARIABLE), USAGE(IN_RANGE), INPUT(VARIABLE),      \
        0x75, 6, USAGE(CONTACT_ID), 0x95, 1, INPUT(VARIABLE)
#define POSITION                                                                                   \
    PAGE(DESKTOP), 0x16, 0, 0, 0x26, 0xff, 0x0f, 0x75, 16, 0x55, 0, 0x65, 0, USAGE(X),             \
        PHYSICAL_MAX(0), INPUT(VARIABLE), USAGE(Y)

// clang-format off
const uint8_t touch_report[] = {
    PAGE(DIGITIZERS), USAGE(TOUCH_SCREEN), COLLECTION(APPLICATION),
    USAGE(FINGER), COLLECTION(2), CONTACT_FLAGS, POSITION, INPUT(VARIABLE), END_COLLECTION,
    COLLECTION(2), PAGE(DIGITIZERS), CONTACT_FLAGS, POSITION, INPUT(VARIABLE), END_COLLECTION,
    COLLECTION(2), PAGE(DIGITIZERS), CONTACT_FLAGS, POSITION, 0x46, 0, 0, INPUT(VARIABLE), END_COLLECTION,
    PAGE(DIGITIZERS), USAGE(CONTACT_COUNT), 0x95, 1, 0x75, 8, LOGICAL(0, 8), INPUT(VARIABLE),
    USAGE(CONTACT_LIMIT), 0xb1, VARIABLE, END_COLLECTION
};
_Static_assert(sizeof touch_report == 196, "Flashplay touch report map");

ATT_REPLY(touch_input_id, ATT_READ_REPLY, 0, 1);
ATT_REPLY(touch_output_id, ATT_READ_REPLY, 1, 2);
ATT_REPLY(third_report_id, ATT_READ_REPLY, 4, 2);
ATT_REPLY(gamepad_appearance, ATT_READ_REPLY, WORD(0x03c3));
ATT_REPLY(hid_information, ATT_READ_REPLY, WORD(0x111), 0, 2);
ATT_REPLY(pnp_value, ATT_READ_REPLY, 1, WORD(0x1949), WORD(0x0402), WORD(0));
ATT_REPLY(first_contact, ATT_READ_REPLY, 0, 0, 0, 0, 0, 0, 0, 0);
ATT_REPLY(second_contact, ATT_READ_REPLY, 0, 0, 0, 1, 0, 0, 0, 0);
ATT_REPLY(third_contact, ATT_READ_REPLY, 0, 0, 0, 2, 0, 0, 0, 0);
ATT_REPLY(preferred_parameters, ATT_READ_REPLY, WORD(12), WORD(12), WORD(0), WORD(200));
ATT_REPLY(image_block_name, ATT_READ_REPLY, 'I','m','g',' ','B','l','o','c','k',0);
ATT_REPLY(image_identity_name, ATT_READ_REPLY, 'I','m','g',' ','I','d','e','n','t','i','f','y',0);
ATT_REPLY(manufacturer_name, ATT_READ_REPLY, 'g','h','i','c','b','l','e','-','0','0','0','0','0','0');
ATT_REPLY(empty_report, ATT_READ_REPLY, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
// clang-format on
