#include "bluetooth/tws_data.h"

enum {
    LINK = 1,
    LMP = 2,
    AFH = 3,
    SBC = 7,
    KEYS = 8,
    CALL = 9,
    POWER = 10,
    SLOT = 13,
};

typedef struct {
    uint8_t id, group;
    int (*build)(LmpConnection *, uint8_t *, int);
    void (*sent)(LmpConnection *);
    int (*exchange)(LmpConnection *, uint8_t *, int, uint8_t *);
    void (*acknowledged)(LmpConnection *);
    void (*receive)(LmpConnection *, uint8_t *, int);
    void (*event)(LmpConnection *, int, void *);
} TwsChannel;

_Static_assert(sizeof(TwsChannel) == 28 && offsetof(TwsChannel, build) == 4 &&
                   offsetof(TwsChannel, exchange) == 12 && offsetof(TwsChannel, event) == 24,
               "TWS channel registry");

const TwsChannel tws_channels[] = {
    {LINK, 2, tws_link_build, NULL, tws_link_exchange, NULL, NULL, NULL},
    {LMP, 2, tws_lmp_build, tws_lmp_sent, tws_lmp_exchange, NULL, NULL, NULL},
    {AFH, 2, tws_afh_build, tws_afh_sent, tws_afh_exchange, NULL, tws_afh_receive, NULL},
    {TWS_DATA_CHANNEL, 2, tws_data_build, NULL, tws_data_exchange, NULL, tws_data_receive,
     tws_data_event},
    {SBC, 1, tws_sbc_build, tws_sbc_sent, tws_sbc_exchange, tws_sbc_sent, tws_sbc_receive,
     tws_sbc_event},
    {KEYS, 1, tws_keys_build, tws_keys_sent, tws_keys_exchange, tws_keys_sent, tws_keys_receive,
     tws_keys_event},
    {CALL, 1, tws_call_build, tws_call_sent, tws_call_exchange, tws_call_sent, tws_call_receive,
     tws_call_event},
    {TWS_MEDIA_CHANNEL, 1, tws_media_build, tws_media_sent, tws_media_exchange, tws_media_sent,
     tws_media_receive, tws_media_event},
    {POWER, 3, tws_power_build, NULL, tws_power_exchange, NULL, tws_power_receive, NULL},
    {SLOT, 3, tws_slot_build, NULL, tws_slot_exchange, NULL, tws_slot_receive, NULL},
};

_Static_assert(sizeof tws_channels / sizeof *tws_channels == 10, "BR23 TWS channel count");
