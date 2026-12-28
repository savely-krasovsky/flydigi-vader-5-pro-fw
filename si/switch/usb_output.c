#include "feedback/rumble.h"
#include "input/reports.h"
#include "kernel/message.h"
#include "switch/color_record.h"
#include "switch/report.h"
#include "switch/session_state.h"
#include "switch/subcommand.h"
#include "system/cable.h"
#include "system/connection.h"
#include "system/flags.h"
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
    uint8_t *reply = gamepad_work_report()->bytes;
    link_flags_clear(RESUME_CLASSIC);
    switch (report[1]) {
        case HANDSHAKE_ADDRESS:
            hid_send_address();
            break;
        case HANDSHAKE_CONFIRM:
            for (unsigned i = 0; i < sizeof confirm_reply; ++i)
                reply[i] = confirm_reply[i];
            cable_set_phase(3);
            switch_session.usb = 1;
            usb_send_report(reply, USB_PACKET_SIZE);
            break;
        case HANDSHAKE_BAUD:
            for (unsigned i = 0; i < sizeof baud_reply; ++i)
                reply[i] = baud_reply[i];
            usb_send_report(reply, USB_PACKET_SIZE);
            link_flags_set(RESUME_CLASSIC);
            if (report_flags_test(TIMEOUT_REQUEST)) {
                report_flags_clear(TIMEOUT_REQUEST);
                report_flags_set(SWITCH_DETACH);
            }
            break;
        case HANDSHAKE_TIMEOUT:
            report_flags_set(TIMEOUT_REQUEST);
            break;
    }
}

/* The vendor command targets the Switch SPI color block at 0x6050. */
static bool color_request(const uint8_t *request)
{
    if (!link_flags_test(VENDOR_SESSION) || request[0] != VENDOR_REPORT ||
        request[1] != VENDOR_SYNC)
        return false;
    if (request[2] == SET_COLORS) {
        if (request[3] != COLOR_PAGE || request[4] != COLOR_OFFSET)
            return false;
        uint8_t *colors = (uint8_t *)&switch_session.colors;
        for (unsigned i = 0; i < sizeof switch_session.colors; ++i)
            colors[i] = request[5 + i];
        switch_save_colors(&switch_session.colors);
        switch_load_calibration();
    } else if (request[2] == GET_COLORS) {
        if (request[3] != COLOR_PAGE || request[4] != COLOR_OFFSET)
            return false;
        uint8_t *reply = gamepad_work_report()->bytes;
        switch_load_colors();
        /* The shared report ID is written separately before the vendor payload. */
        volatile uint8_t *report_id = reply;
        *report_id = VENDOR_REPORT;
        reply[1] = VENDOR_SYNC;
        reply[2] = SET_COLORS;
        reply[3] = COLOR_PAGE;
        reply[4] = COLOR_OFFSET;
        const uint8_t *colors = (const uint8_t *)&switch_session.colors;
        for (unsigned i = 0; i < sizeof switch_session.colors; ++i)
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
            switch_session.usb = 1;
            connection_set_link_pending(0);
            link_flags_clear(RESUME_CLASSIC);
            switch_session.subcommand = report[offsetof(SwitchOutput, command)];
            switch_subcommand(report);
            if (switch_session.reply_pending) {
                switch_session.reply_pending = 0;
                usb_send_report(gamepad_work_report()->bytes, USB_PACKET_SIZE);
            }
            break;
        case SWITCH_HANDSHAKE:
            handshake(report);
            break;
        case SWITCH_VIBRATION:
            for (unsigned i = 0; i < sizeof switch_session.rumble; ++i)
                ((uint8_t *)&switch_session.rumble)[i] = report[i];
            switch_rumble_apply();
            return;
    }
    /* A sleep request gets the baud acknowledgement after a tick, even
     * if the command itself already sent an IN report. */
    if (switch_session.suspend_reply) {
        uint8_t *reply = gamepad_work_report()->bytes;
        task_delay(1);
        switch_session.suspend_reply = 0;
        for (unsigned i = 0; i < sizeof baud_reply; ++i)
            reply[i] = baud_reply[i];
        usb_send_report(reply, USB_PACKET_SIZE);
        link_flags_set(RESUME_CLASSIC);
        report_flags_set(SWITCH_SUSPEND);
    }
}
