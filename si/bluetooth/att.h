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

extern uint8_t le_signal_id;
void att_discover(const uint8_t *pdu);
void att_update_parameters(void);

void att_mtu(unsigned mtu);
void att_services(void);
void le_request_parameters(void);
void att_error(uint16_t handle, uint8_t request, uint8_t error);
void att_serial_characteristic(uint16_t start);
void att_descriptors(uint16_t start);
void att_descriptor(uint16_t handle, uint16_t uuid);
void att_write_complete(void);
void att_read_word(uint16_t value);
void att_read_zero(void);
void att_read_enabled(void);
void att_read_value(const void *value, uint8_t length);
void att_read(unsigned handle);
void att_read_blob(unsigned handle, unsigned offset);
/* Up to 244 data octets followed by one readable spare octet. */
void att_blob(const uint8_t *value, unsigned length);

#endif
