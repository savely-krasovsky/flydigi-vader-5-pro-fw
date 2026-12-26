#include "usb/hid.h"
#include "feedback/rumble.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "switch/color_record.h"
#include "switch/subcommand.h"
#include "system/message.h"
#include <string.h>

enum {
    SWITCH_COMMAND = 1,
    SWITCH_VIBRATION = 0x10,
    SWITCH_HANDSHAKE = 0x80,
    HANDSHAKE_ADDRESS = 1,
    HANDSHAKE_CONFIRM = 2,
    HANDSHAKE_BAUD = 3,
    HANDSHAKE_TIMEOUT = 5,
    TIMEOUT_REQUEST = 1u << 17,
    VENDOR_REPORT = 0x55,
    VENDOR_SYNC = 0xaa,
    COLOR_PAGE = 0x60,
    COLOR_OFFSET = 0x50,
    SET_COLORS = 0xa0,
    GET_COLORS = 0xa1
};

uint8_t hid_rx[USB_DMA_STRIDE];

static const uint8_t address_reply[USB_PACKET_SIZE] = {
    0x81, HANDSHAKE_ADDRESS, 0, 3, 0x92, 0x5b, 0, 0xff, 0xff, 0xff};
const uint8_t confirm_reply[USB_PACKET_SIZE] = {0x81, HANDSHAKE_CONFIRM};
const uint8_t baud_reply[USB_PACKET_SIZE] = {0x81, HANDSHAKE_BAUD};

void hid_send_address(void)
{
    controller.motors[MOTOR_LEFT] = 0;
    controller.motors[MOTOR_RIGHT] = 0;
    controller.usb_phase = 2;
    uint8_t *reply = controller.report_work.bytes;
    for (unsigned i = 0; i < sizeof address_reply; i++)
        reply[i] = address_reply[i];
    for (unsigned i = 0; i < sizeof controller.local_address; i++)
        reply[4 + i] = controller.local_address[i];
    controller.switch_mode = SWITCH_STANDARD;
    usb_send_report(reply, USB_PACKET_SIZE);
}

static void handshake(const uint8_t *report)
{
    uint8_t *reply = controller.report_work.bytes;
    controller.flags &= ~RESUME_CLASSIC;
    switch (report[1]) {
        case HANDSHAKE_ADDRESS:
            hid_send_address();
            break;
        case HANDSHAKE_CONFIRM:
            for (unsigned i = 0; i < sizeof confirm_reply; ++i)
                reply[i] = catalog.confirm_reply[i];
            controller.usb_phase = 3;
            controller.switch_usb = 1;
            usb_send_report(reply, USB_PACKET_SIZE);
            break;
        case HANDSHAKE_BAUD:
            for (unsigned i = 0; i < sizeof baud_reply; ++i)
                reply[i] = catalog.baud_reply[i];
            usb_send_report(reply, USB_PACKET_SIZE);
            controller.flags |= RESUME_CLASSIC;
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

/* The vendor command targets the Switch SPI color block at 0x6050. */
static bool color_request(const uint8_t *request)
{
    const volatile uint32_t *flags = &controller.flags;
    if (!(*flags & VENDOR_SESSION) || request[0] != VENDOR_REPORT || request[1] != VENDOR_SYNC)
        return false;
    if (request[2] == SET_COLORS) {
        if (request[3] != COLOR_PAGE || request[4] != COLOR_OFFSET)
            return false;
        uint8_t *colors = (uint8_t *)&controller.colors;
        for (unsigned i = 0; i < sizeof controller.colors; ++i)
            colors[i] = request[5 + i];
        switch_save_colors(&controller.colors);
        switch_load_calibration();
    } else if (request[2] == GET_COLORS) {
        if (request[3] != COLOR_PAGE || request[4] != COLOR_OFFSET)
            return false;
        uint8_t *reply = controller.report_work.bytes;
        switch_load_colors();
        /* The shared report ID is written separately before the vendor payload. */
        volatile uint8_t *report_id = reply;
        *report_id = VENDOR_REPORT;
        reply[1] = VENDOR_SYNC;
        reply[2] = SET_COLORS;
        reply[3] = COLOR_PAGE;
        reply[4] = COLOR_OFFSET;
        const uint8_t *colors = (const uint8_t *)&controller.colors;
        for (unsigned i = 0; i < sizeof controller.colors; ++i)
            reply[5 + i] = colors[i];
        usb_send_report(reply, USB_PACKET_SIZE);
        return true;
    }
    return false;
}

static void switch_output(const uint8_t *report)
{
    if (color_request(report))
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
                usb_send_report(controller.report_work.bytes, USB_PACKET_SIZE);
            }
            break;
        case SWITCH_HANDSHAKE:
            handshake(report);
            break;
        case SWITCH_VIBRATION:
            for (unsigned i = 0; i < sizeof controller.switch_rumble; ++i)
                ((uint8_t *)&controller.switch_rumble)[i] = report[i];
            switch_rumble_apply();
            return;
    }
    /* A sleep request gets the baud acknowledgement after a tick, even
     * if the command itself already sent an IN report. */
    if (controller.suspend_reply) {
        uint8_t *reply = controller.report_work.bytes;
        task_delay(1);
        controller.suspend_reply = 0;
        for (unsigned i = 0; i < sizeof baud_reply; ++i)
            reply[i] = catalog.baud_reply[i];
        usb_send_report(reply, USB_PACKET_SIZE);
        controller.flags |= RESUME_CLASSIC;
        controller.report_flags |= SWITCH_SUSPEND;
    }
}

void hid_process(void)
{
    uint8_t ready = controller.hid_ready_mask;
    if (!ready)
        return;
    uint8_t *report = controller.hid_output;
    if (ready & HID_FIRST_READY) {
        memcpy(report, controller.hid_mailbox[0], USB_PACKET_SIZE);
        controller.hid_ready_mask &= ~HID_FIRST_READY;
    } else if (ready & HID_SECOND_READY) {
        memcpy(report, controller.hid_mailbox[1], USB_PACKET_SIZE);
        controller.hid_ready_mask &= ~HID_SECOND_READY;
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
