#include "sdk/btstack/le_acl.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/att_packet.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/le_session.h"

LeSession le_session;

uint8_t le_signal_id = 1;

static const uint8_t accept_parameters[] = {LE_PACKET(LE_SIGNALING, 6), UPDATE_RESPONSE, 1, WORD(2),
                                            WORD(0)};

void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply)
{
    enum { SIGNAL_ID = ATT_VALUE };
    le_signal_id = identifier;
    for (unsigned i = 0; i < sizeof accept_parameters; i++)
        reply[i] = accept_parameters[i];
    reply[H4_HANDLE] = handle;
    reply[H4_HANDLE + 1] = handle >> 8;
    reply[L2CAP_CHANNEL] = LE_SIGNALING;
    reply[L2CAP_CHANNEL + 1] = 0;
    reply[SIGNAL_ID] = identifier;
    controller_route_acl(reply + H4_HANDLE, sizeof accept_parameters - H4_HANDLE);
}
