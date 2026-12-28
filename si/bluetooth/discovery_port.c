#include "bluetooth/classic_port.h"
#include "bluetooth/discovery.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/random_page.h"

__attribute__((noinline)) void discovery_alarm(unsigned delay)
{
    BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
    BT_DISCOVERY_CLOCK = classic_latch_clock() + delay;
    BT_INTERRUPT_MASK |= BT_DISCOVERY_ALARM;
}

__attribute__((noinline)) uint8_t radio_search_channel(uint8_t frequency)
{
    return radio_frequency_index(frequency);
}
