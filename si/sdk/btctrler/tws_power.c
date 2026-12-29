#include "sdk/btctrler/tws_power.h"
#include "base/state.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/tws.h"
#include <string.h>

MODULE_STATE struct {
    uint8_t samples;
    uint8_t balance;
} tws_power_vote;

/* Power is compared every POWER_PERIOD_POLLS polls. The unit of a sample is unknown. */
enum { POWER_PERIOD_POLLS = 1000, POWER_THRESHOLD = 10, POWER_SAMPLES = 5 };

static uint16_t tws_power_ticks;

int tws_power_build(LmpConnection *link, void *output, int option)
{
    (void)link;
    (void)output;
    (void)option;
    return tws_power_vote.samples != 0;
}

int tws_power_exchange(LmpConnection *link, void *data, int length, void *reply)
{
    (void)link;
    (void)data;
    if (!length && ++tws_power_ticks < POWER_PERIOD_POLLS)
        return 0;
    if (!reply)
        return 0;
    tws_power_ticks = 0;
    memset(reply, 0, sizeof(uint16_t));
    return sizeof(uint16_t);
}

void tws_power_receive(LmpConnection *link, void *data, int length)
{
    (void)link;
    (void)length;
    uint16_t sample = bt_read16(data, 0);
    if (sample < POWER_THRESHOLD) {
        tws_power_vote.samples = 0;
        tws_power_vote.balance = 0;
    } else if (++tws_power_vote.samples >= POWER_SAMPLES) {
        tws_power_vote.samples = 0;
        tws_power_vote.balance = 1;
    }
}

REGISTER_TWS_CHANNEL(tws_power_channel, 10) = {
    .id = TWS_POWER_CHANNEL,
    .group = 3,
    .build = tws_power_build,
    .exchange = tws_power_exchange,
    .receive = tws_power_receive,
};
