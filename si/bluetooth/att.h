#ifndef SI_ATT_H
#define SI_ATT_H

#include <stdint.h>

enum {
    ATT_ERROR = 1,
    ATT_EXCHANGE_MTU = 2,
    ATT_EXCHANGE_MTU_REPLY = 3,
    ATT_FIND_INFORMATION = 4,
    ATT_FIND_INFORMATION_REPLY = 5,
    ATT_FIND_BY_TYPE = 6,
    ATT_FIND_BY_TYPE_REPLY = 7,
    ATT_READ_BY_TYPE = 8,
    ATT_READ_BY_TYPE_REPLY = 9,
    ATT_READ = 10,
    ATT_READ_REPLY = 11,
    ATT_READ_BLOB = 12,
    ATT_READ_BLOB_REPLY = 13,
    ATT_READ_GROUP = 16,
    ATT_READ_GROUP_REPLY = 17,
    ATT_WRITE = 18,
    ATT_WRITE_REPLY = 19,
    ATT_WRITE_COMMAND = 0x52
};

typedef struct {
    uint16_t channel, start, end;
} LeRequest;

_Static_assert(sizeof(LeRequest) == 6, "LE request fields");

enum { LE_HID_PROFILE = 1, LE_SERIAL_PROFILE = 4 };

/* Client Characteristic Configuration Descriptor handles. The same
 * handle can name a different attribute in the other profile. */
enum {
    SERVICE_CHANGED_CCCD = 11,
    SERIAL_TX_CCCD = 15,
    HID_UART_CCCD = 41,
    HID_BATTERY_CCCD = 50,
};

/* ATT replies retain the two little-endian octets of each H4 field.
 * The packet boundary and broadcast bits have already been stripped. */
typedef struct {
    uint8_t handle[2], channel[2];
} AttBearer;
_Static_assert(sizeof(AttBearer) == 4, "ATT handle and channel");

/* The ACL dispatcher snapshots the bearer, attribute handle and type
 * before publishing the shared request. Only writes consume the length,
 * using the low octet of the incoming L2CAP header at dispatch time. */
typedef struct {
    const uint8_t *packet;
    AttBearer bearer;
    uint8_t start[2];
    uint16_t type;
    uint8_t opcode;
} AttQuery;

typedef struct {
    uint8_t opcode, handle[2];
} AttWriteHeader;

_Static_assert(sizeof(AttWriteHeader) == 3, "ATT write prefix");

typedef struct AclPrimary AclPrimary;
typedef struct AclReplies AclReplies;

void att_receive(const AttQuery *query, AclReplies *reply);
void att_update_parameters(void);

void att_mtu(unsigned mtu);
void att_services(void);
void le_request_parameters(void);
void att_error(uint16_t handle, uint8_t request, uint8_t error);
void att_serial_characteristic(uint16_t start);
void att_descriptors(uint16_t start);
void att_descriptor(uint16_t handle, uint16_t uuid);
void att_write_request(uint16_t handle, const uint8_t *packet);
void att_write_command(const uint8_t *packet, int length, AclPrimary *reply);
void att_write_complete(void);
void att_read_word(uint16_t value);
void att_read_zero(void);
void att_read(unsigned handle, const AttBearer *bearer, AclPrimary *reply);
void att_read_blob(uint16_t handle);
/* Up to 244 data octets followed by one readable spare octet. */
void att_blob(const uint8_t *value, uint8_t length);

extern const uint8_t word_reply[12];

#endif
