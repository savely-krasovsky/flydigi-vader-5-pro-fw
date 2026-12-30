#ifndef SI_GAMEPAD_GATT_DATABASE_H
#define SI_GAMEPAD_GATT_DATABASE_H

#include "btstack/le_packet.h"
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

/* The advertising data and the GAP attribute carry the same bytes, without
 * a terminator. Each length includes the field preceding the name. */
#define GAMEPAD_NAME                                                                               \
    'F', 'l', 'y', 'd', 'i', 'g', 'i', ' ', 'V', 'a', 'd', 'e', 'r', ' ', '5', ' ', 'P', 'r', 'o'
enum { GAMEPAD_NAME_BYTES = sizeof((char[]){GAMEPAD_NAME}) };

#define GATT_GROUP(first, last, uuid) WORD(first), WORD(last), WORD(uuid)
#define GATT_DESCRIPTOR(handle, uuid) WORD(handle), WORD(uuid)

#endif
