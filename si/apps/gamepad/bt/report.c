#include "apps/gamepad/bt/report.h"
#include "apps/gamepad/bt/state.h"
#include "include_lib/btstack/hid_input.h"
#include "apps/gamepad/input/reports.h"
#include "kernel/heap.h"
#include "kernel/task.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/lighting/indicator.h"
#include "apps/gamepad/state/mode_state.h"
#include "system/pacing.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/usb/hid.h"
#include <stddef.h>

enum { INTERVAL_MIN = 2, INTERVAL_MAX = 4 };
/* The packets the controller may hold, and the limit of the count of
 * reports that were skipped for that. */
enum { IN_FLIGHT_MAX = 2, OUTSTANDING_MAX = 6 };
enum { FIRST_REPORT_TICKS = 5, EARLY_REPORTS = 3, EARLY_REPORT_TICKS = 10 };
enum { XBOX_PACKET_CAPACITY = 50 };

static void wait_interval(int ticks)
{
    task_delay(ticks);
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
        task_delay(1);
        int32_t timeout = report_timing()->timeout;
        report_set_timeout(timeout ? (int32_t)((uint32_t)timeout - 1) : 0);
        if (mode_state()->mode == MODE_SWITCH && !(++bluetooth_work.switch_divider & 1))
            task_delay(1);
    }
    if (connection_policy()->wireless_ready && report_timing()->paused &&
        (mode_state()->mode == MODE_BLUETOOTH || mode_state()->mode == MODE_FIXED_CLOCK))
        task_delay(2);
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
            task_delay(FIRST_REPORT_TICKS);
        else if (sent <= EARLY_REPORTS)
            task_delay(EARLY_REPORT_TICKS);
    }
    if (mode_state()->mode == MODE_SWITCH)
        send_switch();
    else if (mode_state()->mode == MODE_BLUETOOTH)
        send_xbox();
}
