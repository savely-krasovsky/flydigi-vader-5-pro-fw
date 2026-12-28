#ifndef SI_GATT_H
#define SI_GATT_H

#include "bluetooth/att_packet.h"

enum {
    PRIMARY = 0x2800,
    SECONDARY,
    INCLUDE,
    DEVICE_NAME = 0x2a00,
    PNP_ID = 0x2a50,
    SERVER_FEATURES = 0x2b3a,
    GAP = 0x1800,
    GATT = 0x1801,
    BATTERY = 0x180f,
    HID = 0x1812,
    NOT_FOUND = 10,
    LAST_HANDLE = 0xffff
};

enum { READ_PAYLOAD = 22, REPORT_MAP_HANDLE = 21 };

enum { ATT_VERSION_LENGTH = 7 };

typedef struct {
    uint8_t header[10];
    char text[ATT_VERSION_LENGTH];
} VersionReply;

extern VersionReply firmware_revision;

#endif
