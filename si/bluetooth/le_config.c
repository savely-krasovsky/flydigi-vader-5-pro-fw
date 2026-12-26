#include "bluetooth/le_config.h"

LeInfo le_info = {
    .version_info = {6, 15, 0, 9, 0x61},
    .version = 8,
    .manufacturer = 120,
    .subversion = 1906,
    .supported_states = {0xff, 0xff, 0xff, 0x1f},
    .tx_power = 1,
    .accept_capacity = 25,
    .resolving_capacity = 1,
};

uint8_t le_accept_count;

void le_accept_init(void)
{
    le_accept_count = 0;
    le_info.accept_list.next = le_info.accept_list.previous = &le_info.accept_list;
}
