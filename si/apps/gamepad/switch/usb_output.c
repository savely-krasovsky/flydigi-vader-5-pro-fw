#include "apps/gamepad/switch/usb_output.h"
#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/switch/color_record.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/subcommand.h"
#include "apps/gamepad/state/cable.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/usb/hid.h"
#include "system/os/os_api.h"

enum {
    SWITCH_HANDSHAKE = 0x80,
    TIMEOUT_REQUEST = 1u << 17,
    VENDOR_REPORT = 0x55,
    VENDOR_SYNC = 0xaa,
    COLOR_PAGE = 0x60,
    COLOR_OFFSET = 0x50,
    SET_COLORS = 0xa0,
    GET_COLORS = 0xa1
};

static const uint8_t confirm_reply[USB_PACKET_SIZE] = {HANDSHAKE_REPLY, HANDSHAKE_CONFIRM};
static const uint8_t baud_reply[USB_PACKET_SIZE] = {HANDSHAKE_REPLY, HANDSHAKE_BAUD};

static void send_baud_reply(void)
{
    uint8_t *reply = gamepad_work_report()->bytes;
    for (unsigned i = 0; i < sizeof baud_reply; ++i)
        reply[i] = baud_reply[i];
    usb_send_report(reply, USB_PACKET_SIZE);
}

static void handshake(SwitchSession *session, const uint8_t *report)
{
    uint8_t *reply = gamepad_work_report()->bytes;
    link_flags_clear(RESUME_CLASSIC);
    switch (report[1]) {
        case HANDSHAKE_ADDRESS:
            switch_send_address(session);
            break;
        case HANDSHAKE_CONFIRM:
            for (unsigned i = 0; i < sizeof confirm_reply; ++i)
                reply[i] = confirm_reply[i];
            cable_set_phase(CABLE_CONFIRMED);
            session->usb = 1;
            usb_send_report(reply, USB_PACKET_SIZE);
            break;
        case HANDSHAKE_BAUD:
            send_baud_reply();
            link_flags_set(RESUME_CLASSIC);
            if (report_flags_test(TIMEOUT_REQUEST)) {
                report_flags_clear(TIMEOUT_REQUEST);
                report_flags_set(SWITCH_DETACH);
            }
            break;
        case HANDSHAKE_TIMEOUT:
            report_flags_set(TIMEOUT_REQUEST);
            break;
        default:
            break;
    }
}

/* The vendor command targets the Switch SPI color block at 0x6050. */
typedef struct {
    uint8_t report, sync, command, page, offset;
    SwitchColors colors;
} ColorRequest;

_Static_assert(offsetof(ColorRequest, colors) == 5, "vendor color request");

static void copy_colors(SwitchColors *dest, const SwitchColors *source)
{
    uint8_t *out = (uint8_t *)dest;
    const uint8_t *in = (const uint8_t *)source;
    for (unsigned i = 0; i < sizeof *dest; ++i)
        out[i] = in[i];
}

static void send_colors(SwitchSession *session)
{
    ColorRequest *reply = (ColorRequest *)gamepad_work_report()->bytes;
    switch_load_colors(session);
    /* The shared report ID is written separately before the vendor payload. */
    volatile uint8_t *report_id = &reply->report;
    *report_id = VENDOR_REPORT;
    reply->sync = VENDOR_SYNC;
    reply->command = SET_COLORS;
    reply->page = COLOR_PAGE;
    reply->offset = COLOR_OFFSET;
    copy_colors(&reply->colors, &session->colors);
    usb_send_report((const uint8_t *)reply, USB_PACKET_SIZE);
}

/* True when the request has been answered. SI goes on to treat a request
 * that sets the colors as a Switch report, which has no such ID. */
static bool color_request(SwitchSession *session, const uint8_t *report)
{
    const ColorRequest *request = (const ColorRequest *)report;
    if (!link_flags_test(VENDOR_SESSION) || request->report != VENDOR_REPORT ||
        request->sync != VENDOR_SYNC)
        return false;
    if (request->command != SET_COLORS && request->command != GET_COLORS)
        return false;
    if (request->page != COLOR_PAGE || request->offset != COLOR_OFFSET)
        return false;
    if (request->command == GET_COLORS) {
        send_colors(session);
        return true;
    }
    copy_colors(&session->colors, &request->colors);
    switch_save_colors(&session->colors);
    switch_read_calibration(session);
    return false;
}

void switch_usb_report(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                       const uint8_t *report)
{
    if (color_request(session, report))
        return;
    switch (report[0]) {
        case SWITCH_COMMAND:
            session->usb = 1;
            policy_set_link_pending(0);
            link_flags_clear(RESUME_CLASSIC);
            session->subcommand = report[offsetof(SwitchOutput, command)];
            switch_subcommand(session, wireless_level, usb_level, report);
            if (session->reply_pending) {
                session->reply_pending = 0;
                usb_send_report(gamepad_work_report()->bytes, USB_PACKET_SIZE);
            }
            break;
        case SWITCH_HANDSHAKE:
            handshake(session, report);
            break;
        case SWITCH_VIBRATION:
            for (unsigned i = 0; i < sizeof session->rumble; ++i)
                ((uint8_t *)&session->rumble)[i] = report[i];
            switch_rumble_apply(session, wireless_level, usb_level);
            return;
        default:
            break;
    }
    /* A sleep request gets the baud acknowledgement after a tick, even
     * if the command itself already sent an IN report. */
    if (session->suspend_reply) {
        os_time_dly(1);
        session->suspend_reply = 0;
        send_baud_reply();
        link_flags_set(RESUME_CLASSIC);
        report_flags_set(SWITCH_SUSPEND);
    }
}
