#include "bluetooth/host.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/att.h"
#include "bluetooth/controller.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/serial.h"
#include "profile/report.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"

void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply)
{
    enum { SIGNAL_ID = 10 };
    startup.runtime.le_signal_id = identifier;
    const uint8_t *form = catalog.serial_literals.accept_parameters;
    unsigned size = sizeof catalog.serial_literals.accept_parameters;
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
static inline void receive_value(const uint8_t *value, int length)
{
    /* The host tests the low half of its word index against a signed
     * length. Both callers derive it from a single L2CAP length byte. */
    for (unsigned i = 0; (uint16_t)i < length; ++i)
        controller.le_write.bytes[i] = value[i];
    controller.le_received = 1;
}

void att_write_request(uint16_t handle, const uint8_t *value, const uint8_t *l2cap_length)
{
    if (__builtin_expect(controller.flashplay.pair == LE_SERIAL_PROFILE, 0)) {
        /* The HID profile never reads the length. The serial path
         * samples it only after selecting the active profile. */
        receive_value(value, l2cap_length[0] - (int)sizeof(AttWriteHeader));
        att_write_complete();
        controller.le_subscribed = 1;
        controller.peer_state = 1;
        controller.update_pause_count = 0;
        serial_receive();
    } else if (controller.flashplay.pair == LE_HID_PROFILE) {
        /* Answer before publishing readiness. The original handle selects
         * the state transition even if delivery changes the live request.
         * The firmware does not inspect the written configuration value. */
        uint8_t *ready;
        switch (handle) {
            case HID_UART_CCCD:
                att_write_complete();
                controller.peer_state = 1;
                ready = &controller.interrupt_state;
                break;
            case HID_BATTERY_CCCD:
                att_write_complete();
                ready = &controller.control_state;
                break;
            default:
                att_write_complete();
                ready = &controller.peer_state;
                break;
        }
        *ready = 1;
    }
    att_update_parameters();
}

void att_write_command(const uint8_t *value, int length, AclPrimary *reply)
{
    receive_value(value, length);
    controller.le_subscribed = 1;
    controller.peer_state = 1;
    flashplay_command(controller.le_write.bytes, length, *reply->main + SHORT_REPLY);
}
