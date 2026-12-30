#ifndef SI_GAMEPAD_GATT_DATABASE_H
#define SI_GAMEPAD_GATT_DATABASE_H

#include <stdint.h>

enum { LE_HID_PROFILE = 1, LE_SERIAL_PROFILE = 4 };

/* SERIAL_SERVICE begins the service of the serial profile. The others are the
 * handles of descriptors that switch notifications on. The two profiles number
 * their attributes separately. */
enum {
    SERVICE_CHANGED_CCCD = 11,
    SERIAL_SERVICE = 12,
    SERIAL_TX_CCCD = 15,
    HID_UART_CCCD = 41,
    HID_BATTERY_CCCD = 50,
};

void att_services(void);
void att_serial_characteristic(uint16_t start);
void att_descriptors(uint16_t start);

enum { READ_PAYLOAD = 22, REPORT_MAP_HANDLE = 21, ATT_VERSION_LENGTH = 7 };
/* The serial profile fits a packet of 128 bytes into a notification. */
enum { SERIAL_MTU = 133 };

#define SERIAL_UUID(id)                                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, id, 0, 0x40, 0x6e

/* The application supplies the fixed GATT replies, each with the H4 type
 * in front and a handle and channel that att_send_reply replaces. */
extern const uint8_t touch_input_id[12];
extern const uint8_t touch_output_id[12];
extern const uint8_t third_report_id[12];
extern const uint8_t gamepad_appearance[12];
extern const uint8_t hid_information[14];
extern const uint8_t found_gatt[14];
extern const uint8_t found_gap[14];
extern const uint8_t service_missing[14];
extern const uint8_t service_range_missing[14];
extern const uint8_t gamepad_configuration[15];
extern const uint8_t hid_group[17];
extern const uint8_t battery_group[17];
extern const uint8_t touch_group[17];
extern const uint8_t pnp_value[17];
extern const uint8_t battery_value[18];
extern const uint8_t gatt_values[18];
extern const uint8_t first_contact[18];
extern const uint8_t second_contact[18];
extern const uint8_t third_contact[18];
extern const uint8_t preferred_parameters[18];
extern const uint8_t battery_include[19];
extern const uint8_t service_descriptors[19];
extern const uint8_t serial_descriptors[19];
extern const uint8_t input_descriptors[19];
extern const uint8_t gamepad_descriptors[19];
extern const uint8_t block_descriptors[19];
extern const uint8_t identify_descriptors[19];
extern const uint8_t uart_descriptors[19];
extern const uint8_t third_contact_descriptors[19];
extern const uint8_t first_contact_descriptors[19];
extern const uint8_t second_contact_descriptors[19];
extern const uint8_t profile_descriptors[19];
extern const uint8_t output_descriptors[19];
extern const uint8_t product_id[20];
extern const uint8_t image_block_name[20];
extern const uint8_t serial_groups[23];
extern const uint8_t image_identity_name[23];
extern const uint8_t manufacturer_name[24];
extern const uint8_t version_values[25];
extern const uint8_t empty_report[30];
extern const uint8_t uart_group[31];
extern const uint8_t profile_group[31];
extern const uint8_t image_group[31];
extern const uint8_t serial_group[31];
extern const uint8_t device_name[32];
extern const uint8_t uart_rx[32];
extern const uint8_t uart_tx[32];
extern const uint8_t profile_value[32];
extern const uint8_t device_values[32];
extern const uint8_t input_values[32];
extern const uint8_t output_values[32];
extern const uint8_t gap_values[32];
extern const uint8_t touch_values[53];
extern const uint8_t image_values[53];
extern const uint8_t gamepad_values[53];
extern const uint8_t touch_report[196];

#endif
