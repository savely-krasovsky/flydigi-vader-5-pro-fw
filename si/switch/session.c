#include "switch/session.h"
#include "switch/session_state.h"

SwitchSession switch_session;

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
