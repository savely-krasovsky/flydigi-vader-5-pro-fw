#ifndef SI_GATT_H
#define SI_GATT_H

#include "include_lib/btstack/att_packet.h"
#include <stdbool.h>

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

enum { DEFAULT_MTU = 23 };

void att_receive(const AttQuery *query, AclReplies *replies);
/* Ask the central for the connection parameters that this device wants. */
void att_update_parameters(void);
void att_reply_name(void);
bool att_server_enabled(void);
void att_subscribe(void);
void att_control_ready(void);

/* The profile answers each request synchronously. The bearer and handle
 * were captured on receipt. The range can change during a callback.
 * The host owns the reply and scratch buffers for the duration of the call. */
void gatt_discover(const AttQuery *query, const LeRequest *range, uint8_t *buffer);
void gatt_read(uint16_t handle, AttBearer bearer, uint8_t *buffer, char text[ATT_TEXT_CAPACITY]);
void gatt_read_blob(uint16_t handle, const LeRequest *range);
void gatt_write_request(uint16_t handle, const uint8_t *value, int length);
void gatt_write_command(const uint8_t *value, int length, uint8_t transfer[ATT_TRANSFER_SIZE]);

#endif
