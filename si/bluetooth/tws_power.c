#include "bluetooth/tws.h"
#include "reconstruction/ram.h"

enum { POWER_PERIOD = 1000, POWER_THRESHOLD = 10, POWER_SAMPLES = 5 };

static uint16_t tws_power_ticks;

int tws_power_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)output;
    (void)option;
    return controller.tws_power_samples != 0;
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
        controller.tws_power_samples = 0;
        controller.tws_power_balance = 0;
    } else if (++controller.tws_power_samples >= POWER_SAMPLES) {
        controller.tws_power_samples = 0;
        controller.tws_power_balance = 1;
    }
}

REGISTER_TWS_CHANNEL(tws_power_channel, 10) = {
    .id = 10,
    .group = 3,
    .build = tws_power_build,
    .exchange = tws_power_exchange,
    .receive = tws_power_receive,
};
