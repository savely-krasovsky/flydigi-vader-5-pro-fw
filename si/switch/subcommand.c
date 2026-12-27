#include "switch/subcommand.h"
#include "switch/request.h"
#include "bluetooth/hid_packet.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include <stdbool.h>

enum { REPLY = 0x21, FACTORY_DIRTY = 1u << 18 };

enum {
    GET_CONTROLLER_STATE = 0x00,
    MANUAL_PAIRING = 0x01,
    DEVICE_INFO = 0x02,
    REPORT_MODE = 0x03,
    TRIGGER_TIME = 0x04,
    GET_PAGE_LIST_STATE = 0x05,
    HCI_STATE = 0x06,
    RESET_PAIRING = 0x07,
    SHIPMENT_STATE = 0x08,
    READ_SPI = 0x10,
    WRITE_SPI = 0x11,
    ERASE_SPI = 0x12,
    RESET_MCU = 0x20,
    MCU_CONFIG = 0x21,
    MCU_STATE = 0x22,
    SET_DATA = 0x24,
    RESET_DATA = 0x25,
    SET_MCU_DATA = 0x28,
    GET_MCU_DATA = 0x29,
    WRITE_GPIO_PORT2 = 0x2a,
    QUERY_MCU_DATA = 0x2b,
    PLAYER_LIGHTS = 0x30,
    GET_PLAYER_LIGHTS = 0x31,
    HOME_LIGHT = 0x38,
    IMU_ENABLE = 0x40,
    IMU_SENSITIVITY = 0x41,
    WRITE_IMU = 0x42,
    READ_IMU = 0x43,
    RUMBLE_ENABLE = 0x48,
    GET_VOLTAGE = 0x50,
    WRITE_GPIO_PORT1 = 0x51,
    READ_GPIO_PORT1 = 0x52,
};

const SwitchReply pairing_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x81,
    .command = MANUAL_PAIRING,
    .data = {1, [8] = 0x25, 8, 'P', 'r', 'o', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
             [30] = 0x68}};

const SwitchReply command_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x80,
    .command = SHIPMENT_STATE};

const SwitchReply device_reply = {
    .id = REPLY,
    .timestamp = 0x15,
    .battery = 0x60,
    .input = {.left_stick = {0x4f, 0xe7, 0x7e}, .right_stick = {0x4a, 0xb8, 0x79}},
    .vibration = 15,
    .ack = 0x82,
    .command = DEVICE_INFO,
    .data = {3, 0x48, 3, 2, 0x98, 0xb6, 0xe9, 0x7a, 0xf3, 0xc9, 1, 2}};

const SwitchReply mcu_reply = {
    .id = REPLY,
    .timestamp = 0xb5,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0x07, 0x7d}, .right_stick = {0x49, 0x28, 0x77}},
    .ack = 0xa0,
    .command = MCU_CONFIG,
    .data = {1, 0, 0xff, 0, 3, 0, 5, 1, [33] = 0x5c}};

typedef union {
    SwitchReplyPacket packet;
    uint8_t bytes[SWITCH_PACKET_CAPACITY];
} ReplyBuffer;

_Static_assert(sizeof(ReplyBuffer) == SWITCH_PACKET_CAPACITY, "Switch reply workspace");

static inline void copy_template(SwitchReply *reply, const SwitchReply *pattern)
{
    const uint8_t *src = (const uint8_t *)pattern;
    uint8_t *dst = (uint8_t *)reply;
    for (unsigned i = 0; i < sizeof *reply; ++i)
        dst[i] = src[i];
}

static inline void prepare(SwitchReplyPacket *packet, const SwitchReply *pattern)
{
    controller.hid_length = sizeof packet->reply;
    hid_write_header(sizeof packet->reply, &packet->header);
    copy_template(&packet->reply, pattern);
}

static inline void begin_command(SwitchReplyPacket *packet, uint8_t id)
{
    prepare(packet, &catalog.command_reply);
    packet->reply.command = id;
}

static inline void sample_input(SwitchReplyPacket *packet)
{
    packet->reply.timestamp = controller.sample_time;
    packet->reply.battery = controller.battery_code;
    switch_reply_input(packet);
}

static inline void usb_reply(const SwitchReply *reply)
{
    const uint8_t *src = (const uint8_t *)reply;
    for (unsigned i = 0; i < sizeof *reply; ++i)
        controller.report_work.bytes[i] = src[i];
    controller.reply_pending = 1;
}

static inline void acl_reply(const SwitchReplyPacket *packet)
{
    hci_send_acl((const uint8_t *)packet + 1, packet->header.acl_size[0] + 4);
    controller.acl_sent++;
}

static inline void send_reply(SwitchReplyPacket *packet)
{
    sample_input(packet);
    if (controller.switch_usb)
        usb_reply(&packet->reply);
    else
        acl_reply(packet);
}

static inline void pair_address(SwitchReply *reply, const SwitchPairingRequest *request)
{
    copy_template(reply, &catalog.pairing_reply);
    for (unsigned i = 0; i < sizeof controller.local_address; ++i)
        reply->data[1 + i] = controller.local_address[i];
    for (unsigned i = 0; i < sizeof controller.peer_address; ++i)
        controller.peer_address[sizeof controller.peer_address - 1 - i] = request->address[i];
}

static inline void pairing_step(SwitchReply *reply, uint8_t step)
{
    copy_template(reply, &catalog.command_reply);
    reply->ack = 0x81;
    reply->command = MANUAL_PAIRING;
    reply->data[0] = step;
}

/* Wired pairing exchanges addresses before the key and confirmation.
 * The wireless path only returns the final status. */
static inline void pair(SwitchReplyPacket *packet, const SwitchPairingRequest *request)
{
    SwitchReply *reply = &packet->reply;
    /* A concurrent report can replace the shared length while pairing
     * selects a transport. The ACL header publishes it again. */
    volatile uint8_t *length = &controller.hid_length;
    *length = sizeof *reply;
    if (!controller.switch_usb) {
        *length = sizeof *reply;
        hid_write_header(sizeof *reply, &packet->header);
        pairing_step(reply, 3);
        sample_input(packet);
        acl_reply(packet);
        return;
    }

    uint8_t step = request->step;
    switch (step) {
        case 1:
            pair_address(reply, request);
            break;
        case 2:
            pairing_step(reply, step);
            for (unsigned i = 0; i < sizeof controller.link_key; ++i)
                reply->data[1 + i] = controller.link_key[sizeof controller.link_key - 1 - i] ^ 0xaa;
            controller.profile_dirty = 1;
            if (controller.peer_address[0] == 0x55 && controller.peer_address[1] == 0xaa)
                controller.flags |= VENDOR_SESSION;
            break;
        case 3:
            pairing_step(reply, step);
            break;
        case 4: {
            uint8_t remaining = sizeof controller.peer_address;
            for (unsigned i = 0; i < sizeof controller.peer_address; ++i) {
                if (request->address[i] !=
                    controller.peer_address[sizeof controller.peer_address - 1 - i])
                    break;
                remaining--;
            }
            if (remaining)
                pair_address(reply, request);
            else
                pairing_step(reply, 3);
            break;
        }
        default:
            pairing_step(reply, 3);
            break;
    }
    sample_input(packet);
    usb_reply(reply);
}

/* The SPI pages are emulated in RAM. Reads and writes sample the
 * transport once, before saving the absolute address and byte count. */
typedef struct {
    bool usb;
    uint16_t address;
    uint8_t length;
    const uint8_t *values;
} PageRequest;

static inline PageRequest page_request(const uint8_t *frame)
{
    bool usb = controller.switch_usb;
    const SwitchOutput *request = (const SwitchOutput *)(usb ? frame : frame + SWITCH_ACL_PREFIX);
    /* The mailbox can be replaced between the low and high byte reads,
     * and again after the address is published but before the length. */
    const volatile SwitchPageHeader *header = &request->page.header;
    uint8_t low = header->low;
    uint8_t high = header->high;
    uint16_t address = low | (high << 8);
    controller.spi_address = address;
    uint8_t length = header->length;
    controller.spi_length = length;
    return (PageRequest){usb, address, length, request->page.values};
}

static inline void page_header(SwitchReplyPacket *packet, PageRequest page, uint8_t operation)
{
    prepare(packet, &catalog.command_reply);
    SwitchReply *reply = &packet->reply;
    reply->ack = 0x90;
    reply->command = operation;
    reply->page.header.low = page.address;
    reply->page.header.high = page.address >> 8;
    reply->page.header.length = page.length;
}

static inline void read_page(SwitchReplyPacket *packet, PageRequest page, const uint8_t *base)
{
    page_header(packet, page, READ_SPI);
    const uint8_t *src = base + (uint8_t)page.address;
    for (unsigned i = 0; i < page.length; i++)
        packet->reply.page.values[i] = src[i];
    sample_input(packet);
    if (page.usb)
        usb_reply(&packet->reply);
    else
        acl_reply(packet);
}

static inline void write_user(SwitchReplyPacket *packet, PageRequest page)
{
    prepare(packet, &catalog.command_reply);
    SwitchReply *reply = &packet->reply;
    reply->ack = 0x80;
    reply->command = WRITE_SPI;
    reply->page.header.low = 0;
    reply->page.header.high = 0;
    reply->page.header.length = 0;
    sample_input(packet);

    uint8_t *dest = (uint8_t *)&controller.switch_user + (uint8_t)page.address;
    for (unsigned i = 0; i < page.length; i++) {
        dest[i] = page.values[i];
        reply->page.values[i] = 0;
    }
    if (page.usb)
        usb_reply(reply);
    else
        acl_reply(packet);
}

static inline void write_factory(SwitchReplyPacket *packet, PageRequest page)
{
    page_header(packet, page, WRITE_SPI);
    sample_input(packet);
    uint8_t *dest = (uint8_t *)&controller.switch_factory + (uint8_t)page.address;
    for (unsigned i = 0; i < page.length; i++)
        dest[i] = page.values[i];
    if (page.usb)
        usb_reply(&packet->reply);
    else
        acl_reply(packet);
    controller.flags |= FACTORY_DIRTY;
}

void switch_subcommand(const uint8_t *frame)
{
    ReplyBuffer buffer;
    SwitchReplyPacket *packet = &buffer.packet;
    SwitchReply *reply = &packet->reply;
    const SwitchOutput *wired = (const SwitchOutput *)frame;
    const SwitchOutput *wireless = (const SwitchOutput *)(frame + SWITCH_ACL_PREFIX);
    /* Dispatch once. A new output can replace the pending command while
     * the reply is being prepared. Each handler uses its own command ID. */
    switch (controller.subcommand) {
        case MANUAL_PAIRING:
            pair(packet, &wired->pairing);
            return;

        case DEVICE_INFO:
            prepare(packet, &catalog.device_reply);
            for (unsigned i = 0; i < sizeof controller.local_address; i++)
                reply->data[4 + i] =
                    controller.local_address[sizeof controller.local_address - 1 - i];
            send_reply(packet);
            return;

        case REPORT_MODE:
            /* On USB the mailbox becomes ready before the mode changes.
             * On ACL the report flags are set before sending. */
            begin_command(packet, REPORT_MODE);
            sample_input(packet);
            if (controller.switch_usb) {
                usb_reply(reply);
                if (wired->data[0] == SWITCH_EXTENDED)
                    controller.switch_mode = SWITCH_EXTENDED;
                else if (wired->data[0] == SWITCH_STANDARD)
                    controller.switch_mode = SWITCH_STANDARD;
            } else {
                if (wireless->data[0] == SWITCH_EXTENDED) {
                    controller.switch_mode = SWITCH_EXTENDED;
                    controller.report_flags |= EXTENDED_REQUEST;
                } else if (wireless->data[0] == SWITCH_STANDARD) {
                    controller.switch_mode = SWITCH_STANDARD;
                    controller.report_flags |= STANDARD_REQUEST;
                }
                acl_reply(packet);
            }
            break;

        case TRIGGER_TIME:
            prepare(packet, &catalog.command_reply);
            reply->ack = 0x83;
            reply->command = TRIGGER_TIME;
            send_reply(packet);
            return;

        case HCI_STATE:
            begin_command(packet, HCI_STATE);
            sample_input(packet);
            if (controller.switch_usb) {
                usb_reply(reply);
                if (!wired->data[0])
                    controller.suspend_reply = 1;
            } else {
                acl_reply(packet);
                if (!wireless->data[0]) {
                    bluetooth_disconnect();
                    controller.wired_requested = 1;
                    controller.disconnect_pending = 0;
                    controller.hid_ready = 0;
                }
            }
            return;

        case SHIPMENT_STATE:
            begin_command(packet, SHIPMENT_STATE);
            send_reply(packet);
            return;

        case READ_SPI: {
            PageRequest page = page_request(frame);
            if (page.address >= 0x8000 && page.address < 0x8040)
                read_page(packet, page, (const uint8_t *)&controller.switch_user);
            else if (page.address >= 0x6000 && page.address <= 0x60a8)
                read_page(packet, page, (const uint8_t *)&controller.switch_factory);
            else
                switch_acknowledge();
            break;
        }

        case WRITE_SPI: {
            PageRequest page = page_request(frame);
            if (page.address >= 0x8000 && page.address < 0x8040)
                write_user(packet, page);
            else if (page.address >= 0x6000 && page.address <= 0x60bf)
                write_factory(packet, page);
            else
                switch_acknowledge();
            return;
        }

        case MCU_CONFIG:
            prepare(packet, &catalog.mcu_reply);
            sample_input(packet);
            if (controller.switch_usb) {
                usb_reply(reply);
            } else {
                if (wireless->data[0] == 0x21) {
                    controller.mcu_mode = wireless->data[2];
                    if (controller.mcu_mode == 4) {
                        const uint8_t *status = (const uint8_t *)&controller.mcu;
                        for (unsigned i = 0; i < 8; ++i)
                            reply->data[i] = status[i];
                    }
                }
                acl_reply(packet);
            }
            break;

        case MCU_STATE:
            begin_command(packet, MCU_STATE);
            sample_input(packet);
            if (controller.switch_usb) {
                usb_reply(reply);
            } else {
                if (!wireless->data[0])
                    controller.report_mode = 0;
                else if (wireless->data[0] == 1 && controller.switch_mode == SWITCH_EXTENDED) {
                    controller.report_flags |= MCU_RESUME;
                    controller.report_mode = 1;
                }
                acl_reply(packet);
            }
            break;

        case PLAYER_LIGHTS:
            begin_command(packet, PLAYER_LIGHTS);
            sample_input(packet);
            if (controller.switch_usb) {
                controller.profile_mask = wired->data[0];
                usb_reply(reply);
            } else {
                controller.profile_mask = wireless->data[0];
                acl_reply(packet);
            }
            controller.flags |= PEER_LINKED;
            controller.indicator_mode = 0;
            controller.switch_startup = 0;
            break;

        case HOME_LIGHT:
            begin_command(packet, HOME_LIGHT);
            send_reply(packet);
            return;

        case IMU_ENABLE:
            begin_command(packet, IMU_ENABLE);
            sample_input(packet);
            if (controller.switch_usb) {
                controller.imu_enabled = wired->data[0] != 0;
                usb_reply(reply);
                if (controller.disconnect_pending) {
                    controller.hid_ready = 0;
                    controller.disconnect_pending = 0;
                    bluetooth_disconnect();
                }
            } else {
                controller.imu_enabled = wireless->data[0] != 0;
                acl_reply(packet);
            }
            controller.imu_enabled = 1;
            break;

        case READ_IMU:
            return;

        case RUMBLE_ENABLE:
            begin_command(packet, RUMBLE_ENABLE);
            send_reply(packet);
            break;

        /* SI acknowledges these commands without running a device operation. */
        case GET_CONTROLLER_STATE:
        case GET_PAGE_LIST_STATE:
        case RESET_PAIRING:
        case ERASE_SPI:
        case RESET_MCU:
        case SET_DATA:
        case RESET_DATA:
        case SET_MCU_DATA:
        case GET_MCU_DATA:
        case WRITE_GPIO_PORT2:
        case QUERY_MCU_DATA:
        case GET_PLAYER_LIGHTS:
        case IMU_SENSITIVITY:
        case WRITE_IMU:
        case GET_VOLTAGE:
        case WRITE_GPIO_PORT1:
        case READ_GPIO_PORT1:
            switch_acknowledge();
            return;

        default:
            /* Unknown IDs also receive an acknowledgement. */
            switch_acknowledge();
            return;
    }
    switch_rumble_receive(frame);
}
