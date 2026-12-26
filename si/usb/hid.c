#include "usb/hid.h"
#include "feedback/rumble.h"
#include "reconstruction/ram.h"
#include "switch/subcommand.h"
#include "system/message.h"
#include <string.h>

enum {
    FIRST_READY = 1,
    SECOND_READY = 2,
    SWITCH_COMMAND = 1,
    SWITCH_VIBRATION = 0x10,
    SWITCH_HANDSHAKE = 0x80,
    HANDSHAKE_ADDRESS = 1,
    HANDSHAKE_CONFIRM = 2,
    HANDSHAKE_BAUD = 3,
    HANDSHAKE_TIMEOUT = 5,
    TIMEOUT_REQUEST = 1u << 17,
    SET_COLORS = 0xa0,
    GET_COLORS = 0xa1
};

uint8_t hid_rx[USB_DMA_STRIDE];

static const uint8_t address_reply[USB_PACKET_SIZE] = {
    0x81, HANDSHAKE_ADDRESS, 0, 3, 0x92, 0x5b, 0, 0xff, 0xff, 0xff};
static const uint8_t confirm_reply[USB_PACKET_SIZE] = {0x81, HANDSHAKE_CONFIRM};
static const uint8_t baud_reply[USB_PACKET_SIZE] = {0x81, HANDSHAKE_BAUD};

unsigned hid_receive(UsbDevice *device, unsigned endpoint)
{
    (void)device;
    unsigned count = usb_read_packet(endpoint, NULL, USB_PACKET_SIZE, false);
    uint8_t ready = controller.hid_ready_mask;
    if (!ready)
        controller.hid_bank = 0;
    unsigned bank = controller.hid_bank;
    /* Even an empty completion publishes a bank. A short packet keeps
     * the rest of the previous transfer in that bank. */
    memcpy(controller.hid_mailbox[bank], hid_rx, count);
    controller.hid_ready_mask = ready | (bank ? SECOND_READY : FIRST_READY);
    controller.hid_bank = !bank;
    return controller.hid_bank;
}

static void send_reply(void)
{
    usb_send_report(controller.report_work.bytes, USB_PACKET_SIZE);
}

void hid_send_address(void)
{
    controller.motors[MOTOR_LEFT] = 0;
    controller.motors[MOTOR_RIGHT] = 0;
    controller.usb_phase = 2;
    uint8_t *reply = controller.report_work.bytes;
    memcpy(reply, address_reply, sizeof address_reply);
    memcpy(reply + 4, controller.local_address, sizeof controller.local_address);
    controller.switch_mode = SWITCH_STANDARD;
    send_reply();
}

static void baud_rate(void)
{
    memcpy(controller.report_work.bytes, baud_reply, sizeof baud_reply);
    send_reply();
    controller.flags |= RESUME_CLASSIC;
}

static void handshake(uint8_t request)
{
    controller.flags &= ~RESUME_CLASSIC;
    switch (request) {
        case HANDSHAKE_ADDRESS:
            hid_send_address();
            break;
        case HANDSHAKE_CONFIRM:
            memcpy(controller.report_work.bytes, confirm_reply, sizeof confirm_reply);
            controller.usb_phase = 3;
            controller.switch_usb = 1;
            send_reply();
            break;
        case HANDSHAKE_BAUD:
            baud_rate();
            if (controller.report_flags & TIMEOUT_REQUEST) {
                controller.report_flags &= ~TIMEOUT_REQUEST;
                controller.report_flags |= SWITCH_DETACH;
            }
            break;
        case HANDSHAKE_TIMEOUT:
            controller.report_flags |= TIMEOUT_REQUEST;
            break;
    }
}

static bool colors(const uint8_t *request)
{
    if (!(controller.flags & VENDOR_SESSION) || request[0] != 0x55 || request[1] != 0xaa ||
        request[3] != 0x60 || request[4] != 0x50)
        return false;
    if (request[2] == SET_COLORS) {
        memcpy(&controller.colors, request + 5, sizeof controller.colors);
        switch_save_colors();
        switch_load_calibration();
    } else if (request[2] == GET_COLORS) {
        uint8_t *reply = controller.report_work.bytes;
        switch_load_colors();
        memcpy(reply, request, 5);
        reply[2] = SET_COLORS;
        memcpy(reply + 5, &controller.colors, sizeof controller.colors);
        send_reply();
        return true;
    }
    return false;
}

static void switch_output(const uint8_t *report)
{
    if (colors(report))
        return;
    switch (report[0]) {
        case SWITCH_COMMAND:
            controller.switch_usb = 1;
            controller.link_pending = 0;
            controller.flags &= ~RESUME_CLASSIC;
            controller.subcommand = report[offsetof(SwitchOutput, command)];
            switch_subcommand(report);
            if (controller.reply_pending) {
                controller.reply_pending = 0;
                send_reply();
            }
            break;
        case SWITCH_HANDSHAKE:
            handshake(report[1]);
            break;
        case SWITCH_VIBRATION:
            memcpy(&controller.switch_rumble, report, sizeof controller.switch_rumble);
            switch_rumble_apply();
            return;
    }
    if (controller.suspend_reply) {
        task_delay(1);
        controller.suspend_reply = 0;
        baud_rate();
        controller.report_flags |= SWITCH_SUSPEND;
    }
}

void hid_process(void)
{
    uint8_t ready = controller.hid_ready_mask;
    if (!ready)
        return;
    uint8_t *report = controller.hid_output;
    if (ready & FIRST_READY) {
        memcpy(report, controller.hid_mailbox[0], USB_PACKET_SIZE);
        controller.hid_ready_mask &= ~FIRST_READY;
    } else if (ready & SECOND_READY) {
        memcpy(report, controller.hid_mailbox[1], USB_PACKET_SIZE);
        controller.hid_ready_mask &= ~SECOND_READY;
    } else {
        controller.hid_ready_mask = 0;
    }

    switch (controller.mode) {
        case MODE_XINPUT:
            if (report[0] == 0 && report[1] == 8)
                rumble_update(report[3], report[4]);
            break;
        case MODE_HID:
            if (report[0] == 1) {
                controller.profile_mask = report[2];
                controller.flags |= PEER_LINKED;
            } else if (report[0] == 2) {
                rumble_update(report[3], report[2]);
            }
            break;
        default:
            switch_output(report);
            break;
    }
}
