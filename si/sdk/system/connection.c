#include "system/connection.h"

static ConnectionState connection_values;

const ConnectionState *connection_state(void)
{
    return &connection_values;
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

void connection_set_reconnect(uint8_t value)
{
    connection_values.reconnect = value;
}

void connection_set_incoming(uint8_t value)
{
    connection_values.incoming = value;
}

void connection_set_control_ready(uint8_t value)
{
    connection_values.control_ready = value;
}

void connection_set_le_handle(LeHandle value)
{
    connection_values.le_handle = value;
}
