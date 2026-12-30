#include "bt/report.h"
#include "base/state.h"
#include "btstack/hid_input.h"
#include "input/reports.h"
#include "system/malloc.h"
#include "switch/report.h"
#include "switch/session.h"
#include "state/connection_policy.h"
#include "state/flags.h"
#include "lighting/indicator.h"
#include "state/mode_state.h"
#include "system/pacing.h"
#include "state/report_timing.h"
#include "usb/app_hid.h"
#include "system/os/os_api.h"
#include <stddef.h>

enum { INTERVAL_MIN = 2, INTERVAL_MAX = 4 };

/* Counts the passes of the report loop for a console while the interval is
 * below INTERVAL_MIN: every second pass waits a tick more. */
MODULE_STATE uint8_t switch_divider;

/* The packets the controller may hold, and the limit of the count of
 * reports that were skipped for that. */
enum { IN_FLIGHT_MAX = 2, OUTSTANDING_MAX = 6 };
enum { FIRST_REPORT_TICKS = 5, EARLY_REPORTS = 3, EARLY_REPORT_TICKS = 10 };
enum { XBOX_PACKET_CAPACITY = 50 };

static void wait_interval(int ticks)
{
    os_time_dly(ticks);
    int32_t left = report_timing()->timeout;
    /* Form the difference before selecting the saturated result. */
    int32_t rest = (int32_t)((uint32_t)left - (uint32_t)ticks);
    report_set_timeout(left >= ticks ? rest : 0);
}

void report_delay(void)
{
    int interval = report_timing()->interval;
    if (interval >= INTERVAL_MIN) {
        wait_interval((interval < INTERVAL_MAX ? interval : INTERVAL_MAX) + 1);
    } else {
        os_time_dly(1);
        int32_t timeout = report_timing()->timeout;
        report_set_timeout(timeout ? (int32_t)((uint32_t)timeout - 1) : 0);
        if (mode_state()->mode == MODE_SWITCH && !(++switch_divider & 1))
            os_time_dly(1);
    }
    if (connection_policy()->wireless_ready && report_timing()->paused &&
        (mode_state()->mode == MODE_BLUETOOTH || mode_state()->mode == MODE_FIXED_CLOCK))
        os_time_dly(2);
}

void hid_send_status(uint8_t status)
{
    enum { HOME_REPORT = 2, PACKET_BYTES = 24 };
    typedef struct {
        HidInputHeader header;
        uint8_t report, value, end;
    } Status;
    _Static_assert(sizeof(Status) == 13 && offsetof(Status, value) == 11, "Xbox Home report");

    Status *packet = malloc(PACKET_BYTES);
    hid_input_header(sizeof packet->report + sizeof packet->value, &packet->header);
    packet->report = HOME_REPORT;
    packet->value = status;
    packet->end = 0;
    hid_send_report(&packet->header);
    free(packet);
}

static void send_xbox(void)
{
    typedef struct {
        HidInputHeader header;
        XboxReport input;
    } Packet;
    Packet *packet = malloc(XBOX_PACKET_CAPACITY);
    hid_input_header(sizeof packet->input, &packet->header);
    const volatile uint8_t *report = (const volatile uint8_t *)&gamepad_reports()->current.xbox;
    uint8_t *input = (uint8_t *)&packet->input;
    for (size_t i = 0; i < sizeof packet->input; ++i)
        input[i] = report[i];
    hid_send_report(&packet->header);
    free(packet);
    report_set_timeout(PACING_TIMEOUT);
}

static void send_simple(void)
{
    typedef struct {
        HidInputHeader header;
        SimpleReport input;
    } Packet;
    Packet *packet = malloc(SWITCH_PACKET_CAPACITY);
    switch_set_hid_length(sizeof packet->input);
    hid_input_header(sizeof packet->input, &packet->header);
    const volatile uint8_t *report = (const volatile uint8_t *)&gamepad_reports()->simple.simple;
    uint8_t *input = (uint8_t *)&packet->input;
    input[0] = SWITCH_SIMPLE;
    for (size_t i = 1; i < sizeof packet->input; i++)
        input[i] = report[i];
    if (switch_state()->usb)
        usb_send_report((const uint8_t *)packet + 1,
                        packet->header.acl_size[0] + SWITCH_ACL_HEADER);
    else
        hid_send_report(&packet->header);
    free(packet);
    report_set_timeout(PACING_TIMEOUT);
    if (switch_count_startup()) {
        indicator_set_profile_mask(LIGHT_FIRST);
        link_flags_set(PEER_LINKED);
        link_flags_clear(SWITCH_PAGE);
    }
}

static void send_switch(void)
{
    uint8_t mode = switch_state()->report_id;
    if (mode == SWITCH_SIMPLE) {
        send_simple();
        return;
    }
    /* The requests of the console carry the extended reports. */
    link_flags_clear(SWITCH_PAGE);
    if (mode == SWITCH_EXTENDED)
        return;
    switch_send_standard();
    report_set_timeout(PACING_TIMEOUT);
}

void report_send(void)
{
    uint32_t completed = pacing_state()->completed;
    uint32_t sent = pacing_state()->sent;
    if (sent > completed + IN_FLIGHT_MAX) {
        unsigned outstanding = pacing_state()->outstanding + 1;
        pacing_set_outstanding(outstanding < OUTSTANDING_MAX ? outstanding : OUTSTANDING_MAX);
        if (report_timing()->timeout <= 0)
            pacing_clear_counts();
        return;
    }
    /* The first packet and the next two use distinct pacing intervals. */
    if (!completed && sent) {
        if (sent <= 1)
            os_time_dly(FIRST_REPORT_TICKS);
        else if (sent <= EARLY_REPORTS)
            os_time_dly(EARLY_REPORT_TICKS);
    }
    if (mode_state()->mode == MODE_SWITCH)
        send_switch();
    else if (mode_state()->mode == MODE_BLUETOOTH)
        send_xbox();
}
