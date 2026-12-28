#include "bluetooth/tws_power.h"
#include "base/state.h"
#include "bluetooth/tws.h"

MODULE_STATE struct {
    uint8_t samples;
    uint8_t balance;
} tws_power_vote;

enum { POWER_PERIOD = 1000, POWER_THRESHOLD = 10, POWER_SAMPLES = 5 };

static uint16_t tws_power_ticks;

int tws_power_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)output;
    (void)option;
    return tws_power_vote.samples != 0;
}

int tws_power_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    (void)link;
    (void)data;
    if (!length && ++tws_power_ticks < POWER_PERIOD)
        return 0;
    if (!reply)
        return 0;
    tws_power_ticks = 0;
    reply[0] = 0;
    reply[1] = 0;
    return 2;
}

void tws_power_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    (void)length;
    uint16_t sample = data[0] | data[1] << 8;
    if (sample < POWER_THRESHOLD) {
        tws_power_vote.samples = 0;
        tws_power_vote.balance = 0;
    } else if (++tws_power_vote.samples >= POWER_SAMPLES) {
        tws_power_vote.samples = 0;
        tws_power_vote.balance = 1;
    }
}

REGISTER_TWS_CHANNEL(tws_power_channel, 10) = {
    .id = 10,
    .group = 3,
    .build = tws_power_build,
    .exchange = tws_power_exchange,
    .receive = tws_power_receive,
};
