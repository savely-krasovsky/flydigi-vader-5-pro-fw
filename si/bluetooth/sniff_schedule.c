#include "bluetooth/sniff_schedule.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"

enum { MINIMUM_INTERVAL = 64 };

void sniff_schedule(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff->interval < MINIMUM_INTERVAL)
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
    if (sniff->timing & 2)
        clock ^= 1u << 26;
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
        mode_change(MODE_SNIFF, connection->handle, sniff->interval);
    }
    interrupt_unlock();
}

void sniff_stopped(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff) {
        sniff->state |= SNIFF_STOPPING;
        sniff_close(connection, sniff->state & SNIFF_ACTIVE);
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
    }
}
