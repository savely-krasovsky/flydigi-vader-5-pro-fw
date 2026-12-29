#include "include_lib/btstack/att.h"
#include "include_lib/btstack/att_packet.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/gatt.h"
#include "include_lib/btstack/hci.h"
#include "sdk/btstack/host_state.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/le_session.h"
#include "system/connection.h"

#pragma const_seg(".ble_att_const")
/* A connection interval of 9 * 1.25 ms, a latency of 99 events and a
 * supervision timeout of 6 s. */
static const uint8_t parameter_request[] = {
    LE_PACKET(LE_SIGNALING, 12), UPDATE_REQUEST, 1, WORD(8), WORD(9), WORD(9), WORD(99), WORD(600)};

static const uint8_t mtu_reply[] = {ATT_PACKET(3), ATT_EXCHANGE_MTU_REPLY, WORD(DEFAULT_MTU)};
static const uint8_t service_reply[] = {ATT_PACKET(20),
                                        ATT_READ_GROUP_REPLY,
                                        6,
                                        WORD(1),
                                        WORD(7),
                                        WORD(GAP),
                                        WORD(8),
                                        WORD(11),
                                        WORD(GATT),
                                        WORD(12),
                                        WORD(16),
                                        WORD(DEVICE_INFORMATION)};
static const uint8_t write_reply[] = {ATT_PACKET(1), ATT_WRITE_REPLY};
static const uint8_t zero_reply[] = {ATT_PACKET(2), ATT_READ_REPLY, 0};
static const uint8_t error_reply[] = {ATT_PACKET(5), ATT_ERROR, ATT_READ_BY_TYPE, WORD(3),
                                      NOT_FOUND};
#pragma const_seg()

const uint8_t word_reply[] = {ATT_PACKET(3), ATT_READ_REPLY, WORD(1)};
static const uint8_t configuration_reply[] = {ATT_PACKET(6), ATT_FIND_INFORMATION_REPLY, 1,
                                              WORD(SERVICE_CHANGED_CCCD),
                                              WORD(CLIENT_CONFIGURATION)};
static const uint8_t descriptor_reply[] = {
    ATT_PACKET(10), ATT_FIND_INFORMATION_REPLY, 1, WORD(SERIAL_TX_CCCD), WORD(CLIENT_CONFIGURATION),
    WORD(16),       WORD(GATT_DECLARATION)};
/* Bits of the properties of a characteristic. */
enum { WRITE = 8, NOTIFY = 16 };
static const uint8_t serial_tx_reply[] = {
    ATT_PACKET(23), ATT_READ_BY_TYPE_REPLY, 21, WORD(13), NOTIFY, WORD(14), SERIAL_UUID(3)};
static const uint8_t serial_rx_reply[] = {
    ATT_PACKET(23), ATT_READ_BY_TYPE_REPLY, 21, WORD(16), WRITE, WORD(17), SERIAL_UUID(2)};

AttBearer att_live_bearer(void)
{
    const uint8_t *handle = (const uint8_t *)&connection_state()->le_handle.value;
    const uint8_t *channel = (const uint8_t *)&le_session.channel;
    return (AttBearer){{handle[0], handle[1]}, {channel[0], channel[1]}};
}

static void copy_reply(uint8_t *buffer, const uint8_t *reply, unsigned size)
{
    for (unsigned i = 0; i < size; i++)
        buffer[i] = reply[i];
}

static void load_reply(uint8_t buffer[SHORT_REPLY], const uint8_t *reply, unsigned size)
{
    copy_reply(buffer, reply, size);
    att_set_bearer(buffer, att_live_bearer());
}

/* Without the H4 type. */
static void send_acl(const uint8_t *packet, unsigned size)
{
    hci_send_acl(packet + H4_HANDLE, size - H4_HANDLE);
}

/* A reply that needs no change besides the bearer. */
static void send_fixed(const uint8_t *reply, unsigned size)
{
    uint8_t buffer[SHORT_REPLY];
    load_reply(buffer, reply, size);
    send_acl(buffer, size);
}

void att_send_reply(uint8_t *buffer, const uint8_t *reply, unsigned size, AttBearer bearer)
{
    copy_reply(buffer, reply, size);
    att_set_bearer(buffer, bearer);
    send_acl(buffer, size);
}

void att_send_value(uint8_t opcode, const uint8_t *value, uint8_t length, AttBearer bearer)
{
    uint8_t reply[ATT_READ_CAPACITY];
    unsigned acl_size = ATT_VALUE - L2CAP_SIZE + length;
    unsigned l2cap_size = ATT_VALUE - ATT_OPCODE + length;
    att_set_bearer(reply, bearer);
    reply[ACL_SIZE] = acl_size;
    reply[ACL_SIZE + 1] = acl_size >> 8;
    reply[L2CAP_SIZE] = l2cap_size;
    reply[L2CAP_SIZE + 1] = l2cap_size >> 8;
    reply[ATT_OPCODE] = opcode;
    for (uint8_t i = 0; i < length; i++)
        reply[ATT_VALUE + i] = value[i];
    send_acl(reply, ATT_VALUE + length);
}

void att_mtu(unsigned mtu)
{
    uint8_t reply[SHORT_REPLY];
    load_reply(reply, mtu_reply, sizeof mtu_reply);
    reply[ATT_VALUE] = mtu;
    reply[ATT_VALUE + 1] = 0;
    send_acl(reply, sizeof mtu_reply);
}

void att_services(void)
{
    send_fixed(service_reply, sizeof service_reply);
}

void le_request_parameters(void)
{
    if (host_state.pending)
        return;
    host_state.pending = 1;
    uint8_t request[SHORT_REPLY];
    load_reply(request, parameter_request, sizeof parameter_request);
    request[L2CAP_CHANNEL] = LE_SIGNALING;
    request[L2CAP_CHANNEL + 1] = 0;
    request[ATT_VALUE] = le_signal_id;
    controller_route_acl(request + H4_HANDLE, sizeof parameter_request - H4_HANDLE);
}

void att_error(uint16_t handle, uint8_t request, uint8_t error)
{
    uint8_t reply[SHORT_REPLY];
    load_reply(reply, error_reply, sizeof error_reply);
    reply[ATT_VALUE] = request;
    reply[ATT_VALUE + 1] = handle;
    reply[ATT_VALUE + 2] = handle >> 8;
    reply[ATT_VALUE + 3] = error;
    send_acl(reply, sizeof error_reply);
}

void att_serial_characteristic(uint16_t start)
{
    if (start == SERIAL_SERVICE)
        send_fixed(serial_tx_reply, sizeof serial_tx_reply);
    else
        send_fixed(serial_rx_reply, sizeof serial_rx_reply);
}

void att_descriptors(uint16_t start)
{
    if (start == SERVICE_CHANGED_CCCD)
        send_fixed(configuration_reply, sizeof configuration_reply);
    else
        send_fixed(descriptor_reply, sizeof descriptor_reply);
}

void att_descriptor(uint16_t handle, uint16_t uuid)
{
    uint8_t reply[SHORT_REPLY];
    load_reply(reply, configuration_reply, sizeof configuration_reply);
    reply[ATT_VALUE + 1] = handle;
    reply[ATT_VALUE + 2] = handle >> 8;
    reply[ATT_VALUE + 3] = uuid;
    reply[ATT_VALUE + 4] = uuid >> 8;
    send_acl(reply, sizeof configuration_reply);
}

void att_write_complete(void)
{
    send_fixed(write_reply, sizeof write_reply);
}

void att_read_word(uint16_t value)
{
    uint8_t reply[SHORT_REPLY];
    load_reply(reply, word_reply, sizeof word_reply);
    reply[ATT_VALUE] = value >> 8;
    send_acl(reply, sizeof word_reply);
}

void att_read_zero(void)
{
    send_fixed(zero_reply, sizeof zero_reply);
}

void att_blob(const uint8_t *value, uint8_t length)
{
    att_send_value(ATT_READ_BLOB_REPLY, value, length, att_live_bearer());
}
