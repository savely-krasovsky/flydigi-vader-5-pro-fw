#include "switch/report.h"
#include "feedback/rumble.h"
#include "reconstruction/ram.h"
#include "switch/color_record.h"
#include "switch/subcommand.h"
#include "kernel/message.h"
#include "usb/hid.h"

enum {
    SWITCH_COMMAND = 1,
    SWITCH_VIBRATION = 0x10,
    SWITCH_HANDSHAKE = 0x80,
    TIMEOUT_REQUEST = 1u << 17,
    VENDOR_REPORT = 0x55,
    VENDOR_SYNC = 0xaa,
    COLOR_PAGE = 0x60,
    COLOR_OFFSET = 0x50,
    SET_COLORS = 0xa0,
    GET_COLORS = 0xa1
};

static const uint8_t confirm_reply[USB_PACKET_SIZE] = {0x81, HANDSHAKE_CONFIRM};
static const uint8_t baud_reply[USB_PACKET_SIZE] = {0x81, HANDSHAKE_BAUD};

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
                reply[i] = confirm_reply[i];
            controller.usb_phase = 3;
            controller.switch_usb = 1;
            usb_send_report(reply, USB_PACKET_SIZE);
            break;
        case HANDSHAKE_BAUD:
            for (unsigned i = 0; i < sizeof baud_reply; ++i)
                reply[i] = baud_reply[i];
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

void switch_usb_output(const uint8_t *report)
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
            reply[i] = baud_reply[i];
        usb_send_report(reply, USB_PACKET_SIZE);
        controller.flags |= RESUME_CLASSIC;
        controller.report_flags |= SWITCH_SUSPEND;
    }
}

