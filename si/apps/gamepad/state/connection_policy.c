#include "apps/gamepad/state/connection_policy.h"

static ConnectionPolicy policy_values;

const ConnectionPolicy *connection_policy(void)
{
    return &policy_values;
}

void policy_set_wireless_ready(uint8_t value)
{
    policy_values.wireless_ready = value;
}

void policy_set_wireless_selected(uint8_t value)
{
    policy_values.wireless_selected = value;
}

void policy_set_wired_requested(uint8_t value)
{
    policy_values.wired_requested = value;
}

void policy_set_link_pending(uint8_t value)
{
    policy_values.link_pending = value;
}

void policy_set_connect_enabled(uint8_t value)
{
    policy_values.connect_enabled = value;
}

void policy_set_retry_phase(uint8_t value)
{
    policy_values.retry_phase = value;
}

void policy_set_retry_action(uint8_t value)
{
    policy_values.retry_action = value;
}

void policy_set_retry_delay(uint8_t value)
{
    policy_values.retry_delay = value;
}

void policy_set_connect_delay(uint16_t value)
{
    policy_values.connect_delay = value;
}

void policy_set_reconnect_time(uint16_t value)
{
    policy_values.reconnect_time = value;
}

void policy_set_retry_ticks(uint16_t value)
{
    policy_values.retry_ticks = value;
}

void policy_set_wake_delay(uint16_t value)
{
    policy_values.wake_delay = value;
}

bool policy_count_retry(void)
{
    return policy_values.retry_ticks && !--policy_values.retry_ticks;
}

bool policy_count_connect(void)
{
    return policy_values.connect_delay && !--policy_values.connect_delay;
}
