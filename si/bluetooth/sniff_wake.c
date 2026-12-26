#include "bluetooth/sniff_schedule.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff_window.h"
#include "bluetooth/commands.h"

enum { CLOCK_WRAP_GUARD = 4800 };

/* The master suspends its frame two slots before reopening the window.
 * The slave already accounts for the extra receive time in its wake offset. */
void sniff_prepare(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    radio_sniff_window(connection->link, SNIFF_SUSPEND);
    slot_timer_set(sniff->timer, sniff_wake, connection, PREPARE_SLOTS);
}

static void sniff_listen(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    /* Hold the extension across scheduling, but read the new attempt count. */
    uint8_t extension = sniff_extension(sniff);
    activity_run_for(&connection->link->activity, 2 * sniff->attempts + extension + 4);
    slot_timer_set(sniff->timer, sniff_sleep, connection, 2 * sniff->attempts + extension);
    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (clock > CLASSIC_CLOCK_WRAP - CLOCK_WRAP_GUARD)
        sniff_request_exit(connection);
    if (native > CLASSIC_CLOCK_WRAP - CLOCK_WRAP_GUARD)
        sniff_request_exit(connection);
    if (sniff->state & EXIT_PENDING) {
        sniff->state &= ~EXIT_PENDING;
        sniff->state |= LOCAL_REQUEST | SNIFF_EXTENDING;
        lmp_request(connection, opcode_only, UNSNIFF_REQUEST << 1);
    }
}

void sniff_wake(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    radio_sniff_window(connection->link, SNIFF_START);
    sniff_wake_primary(connection);
    activity_run(&connection->link->activity);
    if (sniff->wake_offset > 0)
        slot_timer_set(sniff->timer, sniff_listen, connection, sniff->wake_offset);
    else
        sniff_listen(connection);
}
