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

/* Where a reply goes, little endian. The handle is without its flag bits. */
typedef struct {
    uint8_t handle[2], channel[2];
} AttBearer;
_Static_assert(sizeof(AttBearer) == 4, "ATT handle and channel");

/* A request as it arrived. le_session.request can change while it is handled. */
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

void att_mtu(unsigned mtu);
void att_services(void);
void le_request_parameters(void);
void att_error(uint16_t handle, uint8_t request, uint8_t error);
void att_serial_characteristic(uint16_t start);
void att_descriptors(uint16_t start);
void att_descriptor(uint16_t handle, uint16_t uuid);
void att_write_complete(void);
/* Reply with the high byte of value and a zero. */
void att_read_word(uint16_t value);
void att_read_zero(void);
void att_blob(const uint8_t *value, uint8_t length);

extern const uint8_t word_reply[12];

#endif
