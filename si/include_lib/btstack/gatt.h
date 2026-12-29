#ifndef SI_GATT_H
#define SI_GATT_H

#include "include_lib/btstack/att_packet.h"

/* UUIDs of attribute types, services and characteristics. */
enum {
    PRIMARY = 0x2800,
    SECONDARY,
    INCLUDE,
    USER_DESCRIPTION = 0x2901,
    EXTERNAL_REPORT_REFERENCE = 0x2907,
    REPORT_REFERENCE = 0x2908,
    DEVICE_NAME = 0x2a00,
    APPEARANCE = 0x2a01,
    PREFERRED_PARAMETERS = 0x2a04,
    SERVICE_CHANGED = 0x2a05,
    BATTERY_LEVEL = 0x2a19,
    FIRMWARE_REVISION = 0x2a26,
    MANUFACTURER_NAME = 0x2a29,
    HID_INFORMATION = 0x2a4a,
    REPORT_MAP = 0x2a4b,
    HID_CONTROL_POINT = 0x2a4c,
    REPORT = 0x2a4d,
    PROTOCOL_MODE = 0x2a4e,
    PNP_ID = 0x2a50,
    SERVER_FEATURES = 0x2b3a,
    GAP = 0x1800,
    GATT = 0x1801,
    DEVICE_INFORMATION = 0x180a,
    BATTERY = 0x180f,
    HID = 0x1812
};

/* An error code, and the end of an open range of handles. */
enum { NOT_FOUND = 10, LAST_HANDLE = 0xffff };

enum { READ_PAYLOAD = 22, REPORT_MAP_HANDLE = 21 };

/* The serial profile fits a packet of 128 bytes into a notification. */
enum { DEFAULT_MTU = 23, SERIAL_MTU = 133 };

void att_receive(const AttQuery *query, AclReplies *replies);
/* Ask the central for the connection parameters that this device wants. */
void att_update_parameters(void);

#endif
