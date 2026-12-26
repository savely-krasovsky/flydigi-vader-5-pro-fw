#include "bluetooth/att.h"
#include "bluetooth/controller.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum { ATT_CID = 4, LE_SIGNALING = 5, PARAMETER_REQUEST = 0x12 };
enum { GATT_DECLARATION = 0x2803, CLIENT_CONFIGURATION = 0x2902 };

/* H4 templates have a default handle. The host supplies the current
 * handle and channel before passing the ACL part to the transport. */
#define WORD(x)              ((x) & 0xff), ((x) >> 8)
#define LE_PACKET(cid, size) HCI_ACL, 0x4a, 0, WORD((size) + 4), WORD(size), WORD(cid)
#define ATT_PACKET(size)     LE_PACKET(ATT_CID, size)
#define SERIAL_UUID(id)                                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, id, 0, 0x40, 0x6e

static const uint8_t parameter_request[] = {LE_PACKET(LE_SIGNALING, 12),
                                            PARAMETER_REQUEST,
                                            1,
                                            WORD(8),
                                            WORD(9),
                                            WORD(9),
                                            WORD(99),
                                            WORD(600)};
static const uint8_t mtu_reply[] = {ATT_PACKET(3), ATT_EXCHANGE_MTU_REPLY, WORD(23)};
static const uint8_t service_reply[] = {
    ATT_PACKET(20), ATT_READ_GROUP_REPLY, 6,        WORD(1),  WORD(7),     WORD(0x1800), WORD(8),
    WORD(11),       WORD(0x1801),         WORD(12), WORD(16), WORD(0x180a)};
static const uint8_t write_reply[] = {ATT_PACKET(1), ATT_WRITE_REPLY};
static const uint8_t zero_reply[] = {ATT_PACKET(2), ATT_READ_REPLY, 0, 0};
static const uint8_t error_reply[] = {ATT_PACKET(5), ATT_ERROR, ATT_READ_BY_TYPE, WORD(3), 10};
static const uint8_t word_reply[] = {ATT_PACKET(3), ATT_READ_REPLY, WORD(1)};
static const uint8_t configuration_reply[] = {ATT_PACKET(6), ATT_FIND_INFORMATION_REPLY, 1,
                                              WORD(11), WORD(CLIENT_CONFIGURATION)};
static const uint8_t descriptor_reply[] = {
    ATT_PACKET(10), ATT_FIND_INFORMATION_REPLY, 1, WORD(15), WORD(CLIENT_CONFIGURATION),
    WORD(16),       WORD(GATT_DECLARATION)};
static const uint8_t serial_reply[] = {ATT_PACKET(23), ATT_READ_BY_TYPE_REPLY, 21, WORD(13), 0x10,
                                       WORD(14),       SERIAL_UUID(1)};
static const uint8_t serial_notify[] = {SERIAL_UUID(3)};
static const uint8_t serial_write[] = {SERIAL_UUID(2)};

enum {
    H4_HANDLE = 1,
    ACL_SIZE = 3,
    L2CAP_SIZE = 5,
    L2CAP_CHANNEL = 7,
    ATT_OPCODE = 9,
    ATT_VALUE = 10,
    SHORT_REPLY = 50
};

/* Keep a private copy of the H4 template for each outgoing response.
 * The fields on the wire and the native PI32v2 words are little endian. */
#define LOAD_REPLY(dst, src)                                                                       \
    do {                                                                                           \
        _Static_assert(sizeof(src) <= sizeof(dst), "short ATT reply");                             \
        for (unsigned i = 0; i < sizeof(src); i++)                                                 \
            (dst)[i] = (src)[i];                                                                   \
        const uint8_t *handle_bytes = (const uint8_t *)&controller.le_handle;                      \
        const uint8_t *channel_bytes = (const uint8_t *)&controller.att_channel;                   \
        (dst)[H4_HANDLE] = handle_bytes[0];                                                        \
        (dst)[H4_HANDLE + 1] = handle_bytes[1];                                                    \
        (dst)[L2CAP_CHANNEL] = channel_bytes[0];                                                   \
        (dst)[L2CAP_CHANNEL + 1] = channel_bytes[1];                                               \
    } while (0)

void att_mtu(unsigned mtu)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, mtu_reply);
    reply[ATT_VALUE] = mtu;
    reply[ATT_VALUE + 1] = 0;
    hci_send_acl(reply + 1, sizeof mtu_reply - 1);
}

void att_services(void)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, service_reply);
    hci_send_acl(reply + 1, sizeof service_reply - 1);
}

uint8_t le_signal_id = 1;

void le_request_parameters(void)
{
    if (controller.host_pending)
        return;
    controller.host_pending = 1;
    uint8_t request[SHORT_REPLY];
    LOAD_REPLY(request, parameter_request);
    request[L2CAP_CHANNEL] = LE_SIGNALING;
    request[L2CAP_CHANNEL + 1] = 0;
    request[ATT_VALUE] = le_signal_id;
    controller_route_acl(request + 1, sizeof parameter_request - 1);
}

void att_error(uint16_t handle, uint8_t request, uint8_t error)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, error_reply);
    reply[ATT_VALUE] = request;
    reply[ATT_VALUE + 1] = handle;
    reply[ATT_VALUE + 2] = handle >> 8;
    reply[ATT_VALUE + 3] = error;
    hci_send_acl(reply + 1, sizeof error_reply - 1);
}

void att_serial_characteristic(uint16_t start)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, serial_reply);
    uint8_t notify = start == 12;
    const uint8_t *uuid = notify ? serial_notify : serial_write;
    reply[ATT_VALUE + 1] = notify ? 13 : 16;
    reply[ATT_VALUE + 2] = 0;
    reply[ATT_VALUE + 3] = notify ? 0x10 : 8;
    reply[ATT_VALUE + 4] = notify ? 14 : 17;
    reply[ATT_VALUE + 5] = 0;
    for (unsigned i = 0; i < 16; i++)
        reply[ATT_VALUE + 6 + i] = uuid[i];
    hci_send_acl(reply + 1, sizeof serial_reply - 1);
}

void att_descriptors(uint16_t start)
{
    uint8_t reply[SHORT_REPLY];
    unsigned size;
    if (start == 11) {
        size = sizeof configuration_reply;
        LOAD_REPLY(reply, configuration_reply);
    } else {
        size = sizeof descriptor_reply;
        LOAD_REPLY(reply, descriptor_reply);
    }
    hci_send_acl(reply + 1, size - 1);
}

void att_descriptor(uint16_t handle, uint16_t uuid)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, configuration_reply);
    reply[ATT_VALUE + 1] = handle;
    reply[ATT_VALUE + 2] = handle >> 8;
    reply[ATT_VALUE + 3] = uuid;
    reply[ATT_VALUE + 4] = uuid >> 8;
    hci_send_acl(reply + 1, sizeof configuration_reply - 1);
}

void att_write_complete(void)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, write_reply);
    hci_send_acl(reply + 1, sizeof write_reply - 1);
}

/* Only the high input octet is returned, followed by zero. */
void att_read_word(uint16_t value)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, word_reply);
    reply[ATT_OPCODE] = ATT_READ_REPLY;
    reply[ATT_VALUE] = value >> 8;
    hci_send_acl(reply + 1, sizeof word_reply - 1);
}

/* Only one value byte is transmitted. */
void att_read_zero(void)
{
    uint8_t reply[SHORT_REPLY];
    LOAD_REPLY(reply, zero_reply);
    hci_send_acl(reply + 1, sizeof zero_reply - 2);
}

void att_blob(const uint8_t *value, unsigned length)
{
    uint8_t reply[255];
    const uint8_t *handle = (const uint8_t *)&controller.le_handle;
    const uint8_t *channel = (const uint8_t *)&controller.att_channel;
    reply[H4_HANDLE] = handle[0];
    reply[H4_HANDLE + 1] = handle[1];
    reply[ACL_SIZE] = length + 5;
    reply[ACL_SIZE + 1] = (length + 5) >> 8;
    reply[L2CAP_SIZE] = length + 1;
    reply[L2CAP_SIZE + 1] = (length + 1) >> 8;
    reply[L2CAP_CHANNEL] = channel[0];
    reply[L2CAP_CHANNEL + 1] = channel[1];
    reply[ATT_OPCODE] = ATT_READ_BLOB_REPLY;
    /* The caller supplies one spare octet. The copy includes this
     * octet, while the transmitted length excludes it. */
    for (uint8_t i = 0; i < length + 1; i++)
        reply[ATT_VALUE + i] = value[i];
    hci_send_acl(reply + 1, length + 9);
}
