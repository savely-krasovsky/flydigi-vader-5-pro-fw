#include "bluetooth/tws_data.h"

enum {
    LINK = 1,
    LMP = 2,
    AFH = 3,
    KEYS = 8,
    CALL = 9,
    POWER = 10,
    SLOT = 13,
};

/* Channels with exported protocol handlers live here. The audio
 * modules own their descriptors and keep their callbacks private. */
const TwsChannel tws_transport_channels[] = {
    {LINK, 2, tws_link_build, NULL, tws_link_exchange, NULL, NULL, NULL},
    {LMP, 2, tws_lmp_build, tws_lmp_sent, tws_lmp_exchange, NULL, NULL, NULL},
    {AFH, 2, tws_afh_build, tws_afh_sent, tws_afh_exchange, NULL, tws_afh_receive, NULL},
    {TWS_DATA_CHANNEL, 2, tws_data_build, NULL, tws_data_exchange, NULL, tws_data_receive,
     tws_data_event},
};

const TwsChannel tws_peer_channels[] = {
    {KEYS, 1, tws_keys_build, tws_keys_sent, tws_keys_exchange, tws_keys_sent, tws_keys_receive,
     tws_keys_event},
    {CALL, 1, tws_call_build, tws_call_sent, tws_call_exchange, tws_call_sent, tws_call_receive,
     tws_call_event},
};

const TwsChannel tws_control_channels[] = {
    {POWER, 3, tws_power_build, NULL, tws_power_exchange, NULL, tws_power_receive, NULL},
    {SLOT, 3, tws_slot_build, NULL, tws_slot_exchange, NULL, tws_slot_receive, NULL},
};
