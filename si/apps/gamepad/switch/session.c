#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/request.h"
#include "apps/gamepad/switch/usb_output.h"
#include "apps/gamepad/switch/wireless_output.h"

/* The state of the Switch modes. Only the calls from outside, in this file,
 * name it; everything else gets it from them. */
static SwitchSession switch_session;

/* The last low amplitude of a vibration on each transport, which a later
 * report on it can double. Both motors share it. */
static uint8_t wireless_level;
static uint8_t usb_level;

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

void switch_requests(void)
{
    switch_serve_requests(&switch_session, &wireless_level, &usb_level);
}

void switch_send_standard(void)
{
    switch_send_input(&switch_session);
}

void hid_send_address(void)
{
    switch_send_address(&switch_session);
}

void switch_usb_output(const uint8_t *report)
{
    switch_usb_report(&switch_session, &wireless_level, &usb_level, report);
}

void hid_output(const uint8_t *packet, ClassicRequest request)
{
    hid_wireless_output(&switch_session, &wireless_level, &usb_level, packet, request);
}

void switch_load_calibration(void)
{
    switch_read_calibration(&switch_session);
}
