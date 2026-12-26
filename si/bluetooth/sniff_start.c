/* BR23 puts the owner check, its inline helpers and the first anchor in
 * classic_lmp_code. The first timer callback uses a short call here. */
#pragma code_seg(".text.classic_lmp_code.start")

#include "bluetooth/sniff_schedule.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff_window.h"

uint8_t active_sniff_links;

uint8_t sniff_primary(LmpConnection *connection)
{
    bool assigned = primary_sniff != NULL;
    bool owner = primary_sniff == connection;
    return assigned && owner;
}

void sniff_begin(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    sniff_wake_primary(connection);
    radio_sniff_window(connection->link, SNIFF_INIT);
    interrupt_lock();
    sniff->state |= SNIFF_ACTIVE;
    ++active_sniff_links;
    interrupt_unlock();
    sniff->wake_instant = (radio_native_clock() + sniff->interval) & (CLASSIC_CLOCK_WRAP - 1);
    radio_idle_enable();
    radio_sniff_window(connection->link, SNIFF_START);
    activity_enable(&connection->link->activity, false);
    activity_run(&connection->link->activity);
    uint8_t extension = sniff_extension(sniff);
    slot_timer_set(sniff->timer, sniff_sleep, connection, 2 * sniff->attempts + extension);
}
