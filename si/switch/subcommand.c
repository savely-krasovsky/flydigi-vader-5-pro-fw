#include "switch/subcommand.h"
#include "base/state.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_packet.h"
#include "input/reports.h"
#include "switch/acknowledge.h"
#include "switch/reply.h"
#include "switch/request.h"
#include "switch/session_state.h"
#include "system/battery.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/indicator.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <stdbool.h>

MODULE_STATE struct {
    uint16_t address;
    uint8_t length;
} spi_read;

SwitchSession switch_session;

enum { FACTORY_DIRTY = 1u << 18 };

static inline void prepare(SwitchReplyPacket *packet, const SwitchReply *pattern)
{
    switch_session.hid_length = sizeof packet->reply;
    hid_write_header(sizeof packet->reply, &packet->header);
    switch_copy_payload(&packet->reply, pattern, sizeof packet->reply);
}

static inline void begin_command(SwitchReplyPacket *packet, uint8_t id)
{
    prepare(packet, &command_reply);
    packet->reply.command = id;
}

static inline void sample_input(SwitchReplyPacket *packet)
{
    packet->reply.timestamp = battery_state()->sample_time;
    packet->reply.battery = battery_state()->code;
    switch_reply_input(packet);
}

/* A new output may replace this byte while the response is
 * being handed to the endpoint or to the ACL queue. */
static inline uint8_t read_argument(const volatile SwitchOutput *output)
{
    return output->data[0];
}

static inline void usb_reply(const SwitchReply *reply)
{
    switch_copy_payload(gamepad_work_report()->bytes, reply, sizeof *reply);
    volatile uint8_t *pending = &switch_session.reply_pending;
    *pending = 1;
}

static inline void acl_reply(const SwitchReplyPacket *packet)
{
    hci_send_acl((const uint8_t *)packet + 1, packet->header.acl_size[0] + 4);
    pacing_set_sent(pacing_state()->sent + 1);
}

static inline void send_reply(SwitchReplyPacket *packet)
{
    sample_input(packet);
    if (switch_session.usb)
        usb_reply(&packet->reply);
    else
        acl_reply(packet);
}

static inline void pair_address(SwitchReply *reply, const SwitchPairingRequest *request)
{
    switch_copy_payload(reply, &pairing_reply, sizeof *reply);
    switch_copy_payload(&reply->data[1], peers_state()->local_address,
                        sizeof peers_state()->local_address);
    switch_pair_peer(request);
}

static inline void pairing_step(SwitchReply *reply, uint8_t step)
{
    switch_copy_payload(reply, &command_reply, sizeof *reply);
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
    volatile uint8_t *length = &switch_session.hid_length;
    *length = sizeof *reply;
    if (!switch_session.usb) {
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
            switch_pair_data(reply);
            peers_set_dirty(1);
            if (peers_state()->address[0] == 0x55 && peers_state()->address[1] == 0xaa)
                link_flags_set(VENDOR_SESSION);
            break;
        case 3:
            pairing_step(reply, step);
            break;
        case 4:
            if (!switch_pair_matches(request))
                pair_address(reply, request);
            else
                pairing_step(reply, 3);
            break;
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
    const uint8_t *frame;
} PageRequest;

enum {
    PAGE_LOW = offsetof(SwitchOutput, page.header.low),
    PAGE_HIGH = offsetof(SwitchOutput, page.header.high),
    PAGE_COUNT = offsetof(SwitchOutput, page.header.length),
    PAGE_VALUES = offsetof(SwitchOutput, page.values)
};

typedef struct {
    unsigned low, high, length;
} PageOffsets;

static inline PageRequest page_request(const uint8_t *frame)
{
    bool usb = switch_session.usb;
    const PageOffsets offsets =
        usb ? (PageOffsets){.low = PAGE_LOW, .high = PAGE_HIGH, .length = PAGE_COUNT}
            : (PageOffsets){.low = PAGE_LOW + SWITCH_ACL_PREFIX,
                            .high = PAGE_HIGH + SWITCH_ACL_PREFIX,
                            .length = PAGE_COUNT + SWITCH_ACL_PREFIX};

    /* The mailbox can be replaced between the low and high byte reads,
     * and again after the address is published but before the length. */
    const volatile uint8_t *bytes = frame;
    uint8_t low = bytes[offsets.low];
    uint8_t high = bytes[offsets.high];
    uint16_t address = low | (high << 8);
    spi_read.address = address;
    uint8_t length = bytes[offsets.length];
    spi_read.length = length;
    return (PageRequest){usb, address, length, frame};
}

static inline bool is_user_page(uint16_t address)
{
    return address >= 0x8000 && address < 0x8040;
}

static inline void page_header(SwitchReplyPacket *packet, PageRequest page, uint8_t operation)
{
    prepare(packet, &command_reply);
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
    switch_copy_payload(packet->reply.page.values, src, page.length);
    sample_input(packet);
    if (page.usb)
        usb_reply(&packet->reply);
    else
        acl_reply(packet);
}

static inline void write_user(SwitchReplyPacket *packet, PageRequest page)
{
    prepare(packet, &command_reply);
    SwitchReply *reply = &packet->reply;
    reply->ack = 0x80;
    reply->command = WRITE_SPI;
    reply->page.header.low = 0;
    reply->page.header.high = 0;
    reply->page.header.length = 0;
    sample_input(packet);

    uint8_t *dest = (uint8_t *)&switch_session.user + (uint8_t)page.address;
    if (page.usb) {
        switch_save_user(dest, page.frame + PAGE_VALUES, reply->page.values, page.length);
        usb_reply(reply);
    } else {
        switch_save_user(dest, page.frame + PAGE_VALUES + SWITCH_ACL_PREFIX, reply->page.values,
                         page.length);
        acl_reply(packet);
    }
}

static inline void write_factory(SwitchReplyPacket *packet, PageRequest page)
{
    page_header(packet, page, WRITE_SPI);
    sample_input(packet);
    uint8_t *dest = (uint8_t *)&switch_session.factory + (uint8_t)page.address;
    if (page.usb) {
        switch_copy_payload(dest, page.frame + PAGE_VALUES, page.length);
        usb_reply(&packet->reply);
    } else {
        switch_copy_payload(dest, page.frame + PAGE_VALUES + SWITCH_ACL_PREFIX, page.length);
        acl_reply(packet);
    }
    link_flags_set(FACTORY_DIRTY);
}

void switch_subcommand(const uint8_t *frame)
{
    uint8_t buffer[SWITCH_PACKET_CAPACITY];
    SwitchReplyPacket *packet = (SwitchReplyPacket *)buffer;
    SwitchReply *reply = &packet->reply;
    const SwitchOutput *wired = (const SwitchOutput *)frame;
    const SwitchOutput *wireless = (const SwitchOutput *)(frame + SWITCH_ACL_PREFIX);
    /* Dispatch once. A new output can replace the pending command while
     * the reply is being prepared. Each handler uses its own command ID. */
    switch (switch_session.subcommand) {
        default:
            /* Unknown IDs also receive an acknowledgement. */
            switch_acknowledge();
            return;

        /* Several documented commands only return an acknowledgement. */
        case GET_CONTROLLER_STATE:
            switch_acknowledge();
            return;

        case MANUAL_PAIRING:
            pair(packet, &wired->pairing);
            return;

        case DEVICE_INFO:
            prepare(packet, &device_reply);
            switch_device_address(reply);
            send_reply(packet);
            return;

        case REPORT_MODE:
            /* On USB the mailbox becomes ready before the mode changes.
             * On ACL the report flags are set before sending. */
            switch_session.hid_length = sizeof packet->reply;
            hid_write_header(sizeof packet->reply, &packet->header);
            switch_mode_reply(packet);
            sample_input(packet);
            if (switch_session.usb) {
                usb_reply(reply);
                uint8_t mode = read_argument(wired);
                if (mode == SWITCH_STANDARD) {
                    switch_session.report_id = SWITCH_STANDARD;
                    switch_rumble_receive(frame);
                    return;
                }
                if (mode == SWITCH_EXTENDED)
                    switch_session.report_id = SWITCH_EXTENDED;
            } else {
                uint8_t mode = read_argument(wireless);
                if (mode == SWITCH_EXTENDED) {
                    switch_session.report_id = SWITCH_EXTENDED;
                    report_flags_set(EXTENDED_REQUEST);
                } else if (mode == SWITCH_STANDARD) {
                    switch_session.report_id = SWITCH_STANDARD;
                    report_flags_set(STANDARD_REQUEST);
                }
                acl_reply(packet);
            }
            switch_rumble_receive(frame);
            return;

        case TRIGGER_TIME:
            prepare(packet, &command_reply);
            reply->ack = 0x83;
            reply->command = TRIGGER_TIME;
            send_reply(packet);
            return;

        case GET_PAGE_LIST_STATE:
            switch_acknowledge();
            return;

        case RESET_PAIRING:
            switch_acknowledge();
            return;

        case SHIPMENT_STATE:
            begin_command(packet, SHIPMENT_STATE);
            send_reply(packet);
            return;

        case READ_SPI: {
            PageRequest page = page_request(frame);
            if (is_user_page(page.address)) {
                read_page(packet, page, (const uint8_t *)&switch_session.user);
            } else if (page.address >= 0x6000 && page.address <= 0x60a8) {
                read_page(packet, page, (const uint8_t *)&switch_session.factory);
            } else {
                switch_acknowledge();
            }
            switch_rumble_receive(frame);
            return;
        }

        case WRITE_SPI: {
            PageRequest page = page_request(frame);
            if (is_user_page(page.address)) {
                write_user(packet, page);
            } else if (page.address >= 0x6000 && page.address <= 0x60bf) {
                write_factory(packet, page);
            } else {
                switch_acknowledge();
            }
            return;
        }

        case ERASE_SPI:
            switch_acknowledge();
            return;

        case RESET_MCU:
            switch_acknowledge();
            return;

        case MCU_CONFIG:
            prepare(packet, &mcu_reply);
            sample_input(packet);
            if (switch_session.usb) {
                usb_reply(reply);
            } else {
                if (wireless->data[0] == 0x21) {
                    switch_session.mcu_mode = wireless->data[2];
                    if (switch_session.mcu_mode == 4)
                        switch_copy_payload(reply->data, &switch_session.mcu, 8);
                }
                acl_reply(packet);
            }
            switch_rumble_receive(frame);
            return;

        case MCU_STATE:
            begin_command(packet, MCU_STATE);
            sample_input(packet);
            if (switch_session.usb) {
                usb_reply(reply);
            } else {
                uint8_t state = wireless->data[0];
                if (state == 0) {
                    switch_session.report_mode = 0;
                } else if (state == 1 && switch_session.report_id == SWITCH_EXTENDED) {
                    report_flags_set(MCU_RESUME);
                    switch_session.report_mode = 1;
                }
                acl_reply(packet);
            }
            switch_rumble_receive(frame);
            return;

        case SET_DATA:
            switch_acknowledge();
            return;

        case RESET_DATA:
            switch_acknowledge();
            return;

        case SET_MCU_DATA:
            switch_acknowledge();
            return;

        case GET_MCU_DATA:
            switch_acknowledge();
            return;

        case WRITE_GPIO_PORT2:
            switch_acknowledge();
            return;

        case QUERY_MCU_DATA:
            switch_acknowledge();
            return;

        case PLAYER_LIGHTS:
            begin_command(packet, PLAYER_LIGHTS);
            sample_input(packet);
            if (switch_session.usb) {
                indicator_set_profile_mask(read_argument(wired));
                usb_reply(reply);
            } else {
                indicator_set_profile_mask(read_argument(wireless));
                acl_reply(packet);
            }
            link_flags_set(PEER_LINKED);
            indicator_set_mode(0);
            switch_session.startup = 0;
            switch_rumble_receive(frame);
            return;

        case GET_PLAYER_LIGHTS:
            switch_acknowledge();
            return;

        case HOME_LIGHT:
            begin_command(packet, HOME_LIGHT);
            send_reply(packet);
            return;

        case IMU_ENABLE:
            begin_command(packet, IMU_ENABLE);
            sample_input(packet);
            if (switch_session.usb) {
                switch_session.imu_enabled = read_argument(wired) != 0;
                usb_reply(reply);
                if (connection_state()->disconnect_pending) {
                    connection_set_hid_ready(0);
                    connection_set_disconnect_pending(0);
                    bluetooth_disconnect();
                }
            } else {
                switch_session.imu_enabled = read_argument(wireless) != 0;
                acl_reply(packet);
            }
            switch_session.imu_enabled = 1;
            switch_rumble_receive(frame);
            return;

        case IMU_SENSITIVITY:
        case WRITE_IMU:
            switch_acknowledge();
            return;

        case READ_IMU:
            return;

        case GET_VOLTAGE:
        case WRITE_GPIO_PORT1:
        case READ_GPIO_PORT1:
            switch_acknowledge();
            return;

        case RUMBLE_ENABLE:
            begin_command(packet, RUMBLE_ENABLE);
            send_reply(packet);
            switch_rumble_receive(frame);
            return;

        case HCI_STATE:
            begin_command(packet, HCI_STATE);
            sample_input(packet);
            if (switch_session.usb) {
                usb_reply(reply);
                if (!read_argument(wired))
                    switch_session.suspend_reply = 1;
            } else {
                acl_reply(packet);
                if (!read_argument(wireless)) {
                    bluetooth_disconnect();
                    connection_set_wired_requested(1);
                    connection_set_disconnect_pending(0);
                    connection_set_hid_ready(0);
                }
            }
            return;
    }
}

const SwitchSession *switch_state(void)
{
    return &switch_session;
}

void switch_set_usb(uint8_t value)
{
    switch_session.usb = value;
}

void switch_set_report_id(uint8_t value)
{
    switch_session.report_id = value;
}

void switch_set_startup(uint8_t value)
{
    switch_session.startup = value;
}

void switch_set_hid_length(uint8_t value)
{
    switch_session.hid_length = value;
}

void switch_set_report_mode(uint8_t value)
{
    switch_session.report_mode = value;
}

bool switch_count_startup(void)
{
    return switch_session.startup && !--switch_session.startup;
}
