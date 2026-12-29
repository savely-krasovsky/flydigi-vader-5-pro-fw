#include "sdk/btstack/le_acl.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/att_packet.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/le_session.h"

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
