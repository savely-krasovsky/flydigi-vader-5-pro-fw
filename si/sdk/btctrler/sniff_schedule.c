#include "sdk/btctrler/sniff_schedule.h"
#include "sdk/btctrler/classic_clock.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/sniff.h"
#include "sdk/btctrler/sniff_cycle.h"
#include "sdk/btctrler/sniff_window.h"
#include "sdk/btctrler/transport.h"

enum { MINIMUM_INTERVAL_SLOTS = 64 };

/* A link leaves sniff mode when one of its clocks is this close to the wrap. */
enum { CLOCK_WRAP_GUARD = 4800 };

/* The radio stays with the link this much longer than the window. */
enum { ACTIVITY_MARGIN_SLOTS = 4 };

void sniff_schedule(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff->interval < MINIMUM_INTERVAL_SLOTS)
        return;
    if (lmp_has_esco() == 1) {
        interrupt_lock();
        if (sniff->timer != UINT8_MAX) {
            slot_timer_release(sniff->timer);
            sniff->timer = UINT8_MAX;
        }
        interrupt_unlock();
        return;
    }

    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    clock = classic_anchor_clock(clock, sniff->timing);
    int delay = sniff->offset - PREPARE_SLOTS - (int)(clock % sniff->interval);
    while (delay + PREPARE_SLOTS < sniff->interval / 2)
        delay += sniff->interval;
    sniff->wake_offset = 0;
    sniff->wake_instant = (native + delay) & (CLASSIC_CLOCK_WRAP - 1);
    slot_timer_schedule(sniff->timer, sniff_begin, connection, delay, native);
}

void sniff_accepted(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    interrupt_lock();
    if (sniff) {
        sniff->negotiations = 0;
        sniff_schedule(connection);
        connection->mode = MODE_SNIFF;
        uint16_t interval = sniff->interval;
        mode_change(connection->mode, connection->handle, interval);
    }
    interrupt_unlock();
}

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
    activity_run_for(&connection->link->activity,
                     2 * sniff->attempts + extension + ACTIVITY_MARGIN_SLOTS);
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
        lmp_request(connection, opcode_only, LMP_UNSNIFF_REQUEST);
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
