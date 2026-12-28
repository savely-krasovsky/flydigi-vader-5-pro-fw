#include "system/connection.h"
#include <stdbool.h>

static ConnectionState connection_values;

const ConnectionState *connection_state(void)
{
    return &connection_values;
}

void connection_set_wireless_ready(uint8_t value)
{
    connection_values.wireless_ready = value;
}

void connection_set_peer(uint8_t value)
{
    connection_values.peer = value;
}

void connection_set_disconnect_pending(uint8_t value)
{
    connection_values.disconnect_pending = value;
}

void connection_set_hid_ready(uint8_t value)
{
    connection_values.hid_ready = value;
}

void connection_set_handle(uint8_t value)
{
    connection_values.handle = value;
}

void connection_set_interrupt_state(uint8_t value)
{
    connection_values.interrupt_state = value;
}

void connection_set_wired_requested(uint8_t value)
{
    connection_values.wired_requested = value;
}

void connection_set_retry_action(uint8_t value)
{
    connection_values.retry_action = value;
}

void connection_set_retry_delay(uint8_t value)
{
    connection_values.retry_delay = value;
}

void connection_set_retry_phase(uint8_t value)
{
    connection_values.retry_phase = value;
}

void connection_set_wireless_selected(uint8_t value)
{
    connection_values.wireless_selected = value;
}

void connection_set_retry_ticks(uint16_t value)
{
    connection_values.retry_ticks = value;
}

void connection_set_connect_delay(uint16_t value)
{
    connection_values.connect_delay = value;
}

void connection_set_reconnect(uint8_t value)
{
    connection_values.reconnect = value;
}

void connection_set_incoming(uint8_t value)
{
    connection_values.incoming = value;
}

void connection_set_connect_enabled(uint8_t value)
{
    connection_values.connect_enabled = value;
}

void connection_set_link_pending(uint8_t value)
{
    connection_values.link_pending = value;
}

void connection_set_reconnect_time(uint16_t value)
{
    connection_values.reconnect_time = value;
}

void connection_set_control_ready(uint8_t value)
{
    connection_values.control_ready = value;
}

void connection_set_wake_delay(uint16_t value)
{
    connection_values.wake_delay = value;
}

void connection_set_le_handle(LeHandle value)
{
    connection_values.le_handle = value;
}

bool connection_count_retry(void)
{
    return connection_values.retry_ticks && !--connection_values.retry_ticks;
}

bool connection_count_connect(void)
{
    return connection_values.connect_delay && !--connection_values.connect_delay;
}
