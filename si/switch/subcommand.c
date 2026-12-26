#include "switch/subcommand.h"
#include "switch/request.h"
#include "bluetooth/bytes.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"
#include <stdbool.h>
#include <string.h>

enum {
    REPLY = 0x21,
    MANUAL_PAIRING = 0x01,
    DEVICE_INFO = 0x02,
    REPORT_MODE = 0x03,
    TRIGGER_TIME = 0x04,
    HCI_STATE = 0x06,
    SHIPMENT_STATE = 0x08,
    READ_SPI = 0x10,
    WRITE_SPI = 0x11,
    MCU_CONFIG = 0x21,
    MCU_STATE = 0x22,
    PLAYER_LIGHTS = 0x30,
    HOME_LIGHT = 0x38,
    IMU_ENABLE = 0x40,
    READ_IMU = 0x43,
    RUMBLE_ENABLE = 0x48,
    FACTORY_DIRTY = 1u << 18,
};

static const SwitchReply pairing_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x81,
    .command = MANUAL_PAIRING,
    .data = {1, [8] = 0x25, 8, 'P', 'r', 'o', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
             [30] = 0x68}};

static const SwitchReply command_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x80,
    .command = SHIPMENT_STATE};

static const SwitchReply device_reply = {
    .id = REPLY,
    .timestamp = 0x15,
    .battery = 0x60,
    .input = {.left_stick = {0x4f, 0xe7, 0x7e}, .right_stick = {0x4a, 0xb8, 0x79}},
    .vibration = 15,
    .ack = 0x82,
    .command = DEVICE_INFO,
    .data = {3, 0x48, 3, 2, 0x98, 0xb6, 0xe9, 0x7a, 0xf3, 0xc9, 1, 2}};

static const SwitchReply mcu_reply = {
    .id = REPLY,
    .timestamp = 0xb5,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0x07, 0x7d}, .right_stick = {0x49, 0x28, 0x77}},
    .ack = 0xa0,
    .command = MCU_CONFIG,
    .data = {1, 0, 0xff, 0, 3, 0, 5, 1, [33] = 0x5c}};

/* Subcommand replies use the charger state. Periodic reports consult the
 * filtered charge level instead. */
void switch_reply_input(SwitchReplyPacket *packet)
{
    uint8_t *input = (uint8_t *)&packet->reply.input;
    const uint8_t *state = (const uint8_t *)&controller.switch_input;
    for (unsigned i = 0; i < sizeof packet->reply.input; ++i)
        input[i] = state[i];
    if (controller.charge_active) {
        packet->reply.input.shared |= 0x80;
        if (controller.charge_status != 4)
            packet->reply.battery |= 0x10;
    }
}

static void send(SwitchReplyPacket *packet)
{
    SwitchReply *reply = &packet->reply;
    controller.hid_length = sizeof *reply;
    reply->timestamp = controller.sample_time;
    reply->battery = controller.battery_code;
    switch_reply_input(packet);
    if (controller.switch_usb) {
        memcpy(controller.report_work.bytes, reply, sizeof *reply);
        controller.reply_pending = 1;
    } else {
        hid_input_header(sizeof *reply, &packet->header);
        hci_send_acl((const uint8_t *)packet + 1, sizeof *packet - 1);
        controller.acl_sent++;
    }
}

void switch_acknowledge(void)
{
    SwitchReplyPacket packet = {.reply = command_reply};
    packet.reply.command = controller.subcommand;
    packet.reply.data[0] = 3;
    send(&packet);
}

static void pair(const uint8_t *request)
{
    SwitchReplyPacket packet = {.reply = command_reply};
    SwitchReply *reply = &packet.reply;
    reply->ack = 0x81;
    reply->command = MANUAL_PAIRING;
    reply->data[0] = 3;
    if (controller.switch_usb) {
        uint8_t address[6];
        bt_reverse(request + 1, address, sizeof address);
        if (request[0] == 1 ||
            (request[0] == 4 && memcmp(controller.peer_address, address, sizeof address))) {
            *reply = pairing_reply;
            memcpy(reply->data + 1, controller.local_address, sizeof address);
            memcpy(controller.peer_address, address, sizeof address);
        } else if (request[0] == 2) {
            reply->data[0] = 2;
            for (unsigned i = 0; i < sizeof controller.link_key; i++)
                reply->data[1 + i] = controller.link_key[sizeof controller.link_key - 1 - i] ^ 0xaa;
            controller.profile_dirty = 1;
            if (controller.peer_address[0] == 0x55 && controller.peer_address[1] == 0xaa)
                controller.flags |= VENDOR_SESSION;
        }
    }
    send(&packet);
}

/* Addresses refer to the two emulated Switch SPI pages in RAM. */
static void spi_transfer(const uint8_t *request)
{
    bool read = controller.subcommand == READ_SPI;
    uint16_t address = bt_read16(request, 0);
    uint8_t length = request[4];
    controller.spi_address = address;
    controller.spi_length = length;

    bool user = address >= 0x8000 && address < 0x8040;
    unsigned factory_end = read ? 0x60a8 : 0x60bf;
    if (!user && (address < 0x6000 || address > factory_end)) {
        switch_acknowledge();
        return;
    }
    uint8_t *page =
        user ? (uint8_t *)&controller.switch_user : (uint8_t *)&controller.switch_factory;
    uint8_t *start = page + (uint8_t)address;
    SwitchReplyPacket packet = {.reply = command_reply};
    SwitchReply *reply = &packet.reply;
    reply->command = controller.subcommand;
    if (read || !user) {
        reply->ack = 0x90;
        reply->data[0] = address;
        reply->data[1] = address >> 8;
        reply->data[4] = length;
    }
    if (read)
        memcpy(reply->data + 5, start, length);
    else
        memcpy(start, request + 5, length);
    send(&packet);
    if (!read && !user)
        controller.flags |= FACTORY_DIRTY;
}

static void power_state(uint8_t state)
{
    if (state)
        return;
    if (controller.switch_usb) {
        controller.suspend_reply = 1;
    } else {
        bluetooth_disconnect();
        controller.wired_requested = 1;
        controller.disconnect_pending = 0;
        controller.hid_ready = 0;
    }
}

static void enable_imu(uint8_t enable, SwitchReplyPacket *packet)
{
    controller.imu_enabled = enable != 0;
    send(packet);
    if (controller.switch_usb && controller.disconnect_pending) {
        controller.hid_ready = 0;
        controller.disconnect_pending = 0;
        bluetooth_disconnect();
    }
    controller.imu_enabled = 1;
}

static void select_report(uint8_t mode)
{
    if (mode == SWITCH_EXTENDED) {
        controller.switch_mode = SWITCH_EXTENDED;
        if (!controller.switch_usb)
            controller.report_flags |= EXTENDED_REQUEST;
    } else if (mode == SWITCH_STANDARD) {
        controller.switch_mode = SWITCH_STANDARD;
        if (!controller.switch_usb)
            controller.report_flags |= STANDARD_REQUEST;
    }
}

void switch_subcommand(const uint8_t *frame)
{
    const SwitchOutput *output =
        (const SwitchOutput *)(frame + (controller.switch_usb ? 0 : SWITCH_ACL_PREFIX));
    const uint8_t *request = output->data;
    SwitchReplyPacket packet = {.reply = command_reply};
    packet.reply.command = controller.subcommand;
    switch (controller.subcommand) {
        case MANUAL_PAIRING:
            pair(request);
            return;
        case DEVICE_INFO:
            packet.reply = device_reply;
            bt_reverse(controller.local_address, packet.reply.data + 4, 6);
            send(&packet);
            return;
        case REPORT_MODE:
            select_report(request[0]);
            send(&packet);
            break;
        case TRIGGER_TIME:
            packet.reply.ack = 0x83;
            send(&packet);
            return;
        case HCI_STATE:
            send(&packet);
            power_state(request[0]);
            return;
        case SHIPMENT_STATE:
        case HOME_LIGHT:
            send(&packet);
            return;
        case READ_SPI:
            spi_transfer(request);
            break;
        case WRITE_SPI:
            spi_transfer(request);
            return;
        case MCU_CONFIG:
            packet.reply = mcu_reply;
            if (!controller.switch_usb && request[0] == 0x21) {
                controller.mcu_mode = request[2];
                if (controller.mcu_mode == 4)
                    memcpy(packet.reply.data, &controller.mcu, 8);
            }
            send(&packet);
            break;
        case MCU_STATE:
            if (!controller.switch_usb) {
                if (request[0] == 0)
                    controller.report_mode = 0;
                else if (request[0] == 1 && controller.switch_mode == SWITCH_EXTENDED) {
                    controller.report_flags |= MCU_RESUME;
                    controller.report_mode = 1;
                }
            }
            send(&packet);
            break;
        case PLAYER_LIGHTS:
            controller.profile_mask = request[0];
            send(&packet);
            controller.flags |= PEER_LINKED;
            controller.indicator_mode = 0;
            controller.switch_startup = 0;
            break;
        case IMU_ENABLE:
            enable_imu(request[0], &packet);
            break;
        case READ_IMU:
            return;
        case RUMBLE_ENABLE:
            send(&packet);
            break;
        default:
            switch_acknowledge();
            return;
    }
    switch_rumble_receive(frame);
}
