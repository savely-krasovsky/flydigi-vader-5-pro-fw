#include "sdk/btstack/le_acl.h"
#include "include_lib/btstack/att_packet.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/flashplay.h"
#include "include_lib/btstack/gatt.h"
#include "sdk/btstack/host_state.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/le_session.h"
#include "include_lib/btstack/serial.h"
#include "system/connection.h"
#include "system/pacing.h"
#include "system/peers.h"

LeSession le_session;

uint8_t le_signal_id = 1;

void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply)
{
    enum { SIGNAL_ID = ATT_VALUE };
    le_signal_id = identifier;
    const uint8_t *form = serial_literals.accept_parameters;
    unsigned size = sizeof serial_literals.accept_parameters;
    for (unsigned i = 0; i < size; i++)
        reply[i] = form[i];
    reply[H4_HANDLE] = handle;
    reply[H4_HANDLE + 1] = handle >> 8;
    reply[L2CAP_CHANNEL] = LE_SIGNALING;
    reply[L2CAP_CHANNEL + 1] = 0;
    reply[SIGNAL_ID] = identifier;
    controller_route_acl(reply + H4_HANDLE, size - H4_HANDLE);
}

/* The flag goes up after the last byte. */
static inline void receive_value(const uint8_t *packet, int length)
{
    /* The length is that of one byte, less a header, so it may be negative. */
    for (unsigned i = 0; (uint16_t)i < length; ++i)
        le_session.write.bytes[i] = packet[(uint16_t)i + RX_ATT_WRITE_VALUE];
    le_session.received = 1;
}

void att_write_request(uint16_t handle, const uint8_t *packet)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        receive_value(packet, att_write_length(packet));
        att_write_complete();
        le_session.subscribed = 1;
        connection_set_peer(1);
        pacing_set_pause_count(0);
        if (le_session.received) {
            le_session.received = 0;
            serial_receive(&le_session.write);
        }
    } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
        /* The answer goes first. A write of zero, which ends the
         * notifications, counts as one that starts them. */
        att_write_complete();
        switch (handle) {
            case HID_UART_CCCD:
                connection_set_peer(1);
                connection_set_interrupt_state(1);
                break;
            case HID_BATTERY_CCCD:
                host_state.control = 1;
                break;
            default:
                connection_set_peer(1);
                break;
        }
    }
    att_update_parameters();
}

void att_write_command(const uint8_t *packet, int length, AclPrimary *reply)
{
    receive_value(packet, length);
    le_session.subscribed = 1;
    connection_set_peer(1);
    flashplay_command(le_session.write.bytes, length, *reply->main + SHORT_REPLY);
}
