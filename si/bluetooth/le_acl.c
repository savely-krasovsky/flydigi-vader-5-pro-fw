#include "bluetooth/acl_reply.h"
#include "bluetooth/att_packet.h"
#include "bluetooth/controller.h"
#include "bluetooth/flashplay.h"
#include "bluetooth/host.h"
#include "bluetooth/host_state.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/le_session.h"
#include "bluetooth/serial.h"
#include "system/connection.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <string.h>

LeSession le_session;

uint8_t le_signal_id = 1;

void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply)
{
    enum { SIGNAL_ID = 10 };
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

/* Both serial writes and Flashplay commands publish the payload in
 * wire order. The shared receive flag goes up after the final byte. */
static inline void receive_value(const uint8_t *packet, int length)
{
    /* The host tests the low half of its word index against a signed
     * length. Both callers derive it from a single L2CAP length byte. */
    for (unsigned i = 0; (uint16_t)i < length; ++i)
        le_session.write.bytes[i] = packet[(uint16_t)i + RX_ATT_WRITE_VALUE];
    le_session.received = 1;
}

void att_write_request(uint16_t handle, const uint8_t *packet)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        /* The HID profile never reads the length. The serial path
         * samples it only after selecting the active profile. */
        receive_value(packet, att_write_length(packet));
        att_write_complete();
        le_session.subscribed = 1;
        connection_set_peer(1);
        pacing_set_pause_count(0);
        serial_receive();
    } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
        /* Answer before publishing readiness. The original handle selects
         * the state transition even if delivery changes the live request.
         * The firmware does not inspect the written configuration value. */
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

void le_identify(const uint8_t classic[6])
{
    le_session.name_size = sizeof advertised_name;
    memcpy(&le_session.advertisement, &advertised_name, sizeof advertised_name);

    /* Each octet wraps independently. */
    memcpy(le_session.address, classic, sizeof le_session.address);
    le_session.address[4] = classic[4] + 34;
    le_session.address[5] = classic[5] + 34;
    le_set_public_address(le_session.address);
}

void le_set_local_key(const uint8_t key[16])
{
    memcpy(le_session.local_key, key, sizeof le_session.local_key);
}
