#include "sdk/btctrler/radio_idle.h"
#include "base/state.h"
#include "sdk/btctrler/activity.h"
#include "sdk/btctrler/activity_state.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/slots.h"

/* The turn of the idle activity, when it asks for sleep and for how long. */
enum { IDLE_SLOTS = 336, SLEEP_DELAY_SLOTS = 8, SLEEP_SLOTS = 322 };

/* A known deadline is worth a sleep if it is further away than this, and the
 * turn then lasts a little beyond it. */
enum { SHORT_IDLE_SLOTS = 64, DEADLINE_MARGIN_SLOTS = 32 };

/* The kinds of activity that keep the radio awake. */
enum { BUSY_ACTIVITIES = RADIO_PAGE | RADIO_INQUIRY | 0xff00 };

static uint8_t idle_timer = UINT8_MAX;

MODULE_STATE struct {
    uint32_t idle_until;
    uint8_t idle_active;
    RadioActivity idle;
} radio_schedule;

void radio_idle_set_deadline(uint32_t clock)
{
    interrupt_lock();
    radio_schedule.idle_until = clock;
    interrupt_unlock();
}

void classic_request_sleep(uint32_t delay)
{
    if (baseband.power.state & 1)
        return;
    uint32_t end = classic_clock() + delay;
    baseband.power.deadline = end > CLASSIC_CLOCK_WRAP ? end - CLASSIC_CLOCK_WRAP : end;
    power_request_sleep();
}

uint32_t classic_sleep_timeout(void *context)
{
    ClassicPower *client = context;
    uint32_t now = classic_clock();
    if (!baseband.power.deadline)
        return 0;
    uint32_t deadline = client->deadline;
    if (!classic_clock_ahead(deadline, now))
        return 0;
    /* Only the ordering test accounts for the native clock wrapping. */
    return (deadline >= now ? deadline - now : now - deadline) * BT_SLOT_US;
}

static void idle_timeout(void *duration)
{
    interrupt_lock();
    slot_timer_release(idle_timer);
    idle_timer = UINT8_MAX;
    interrupt_unlock();
    if (radio_schedule.idle_active)
        classic_request_sleep((uintptr_t)duration);
}

static unsigned idle_start(RadioActivity *activity)
{
    uint32_t end = radio_schedule.idle_until;
    if (end) {
        int32_t remaining = (int32_t)(end - radio_native_clock());
        if (remaining > SHORT_IDLE_SLOTS) {
            if (idle_timer == UINT8_MAX)
                idle_timer = slot_timer_allocate();
            slot_timer_set(idle_timer, idle_timeout,
                           (void *)(uintptr_t)(remaining - SLEEP_DELAY_SLOTS), SLEEP_DELAY_SLOTS);
        }
        activity->slots = remaining + DEADLINE_MARGIN_SLOTS;
    } else {
        activity->slots = IDLE_SLOTS;
        if (idle_timer == UINT8_MAX)
            idle_timer = slot_timer_allocate();
        slot_timer_set(idle_timer, idle_timeout, (void *)SLEEP_SLOTS, SLEEP_DELAY_SLOTS);
    }
    return 0;
}

static unsigned idle_stop(RadioActivity *activity)
{
    (void)activity;
    classic_cancel_sleep();
    return 0;
}

static const ActivityOps idle_ops = {idle_start, idle_stop};

/* The caller holds the interrupt lock for these two. */
static bool links_sleep(void)
{
    const ListHead *links = &baseband.links;
    for (ListHead *entry = links->next; entry != links; entry = entry->next) {
        const RadioLink *link = (const RadioLink *)entry;
        if (link->frame && !(link->mode_flags & MODE_SLEEPING))
            return false;
    }
    return true;
}

static uint16_t queued_kinds(void)
{
    uint16_t kinds = 0;
    for (ListHead *entry = radio_activities.next; entry != &radio_activities; entry = entry->next)
        kinds |= ACTIVITY_OWNER(entry)->kind;
    return kinds;
}

void radio_idle_enable(void)
{
    interrupt_lock();
    if (!links_sleep()) {
        interrupt_unlock();
        return;
    }
    uint16_t busy = queued_kinds();
    interrupt_unlock();
    if (busy & BUSY_ACTIVITIES)
        return;

    /* Paging may have started between the two critical sections. */
    interrupt_lock();
    if (!(queued_kinds() & RADIO_PAGE) && !radio_schedule.idle_active) {
        radio_schedule.idle_active = 1;
        activity_init(&radio_schedule.idle, RADIO_IDLE, IDLE_SLOTS, 0, &idle_ops);
        activity_enqueue(&radio_schedule.idle);
    }
    interrupt_unlock();
}

void radio_idle_disable(void)
{
    interrupt_lock();
    if (radio_schedule.idle_active & 1) {
        radio_schedule.idle_active = 0;
        radio_schedule.idle_until = 0;
        activity_dequeue(&radio_schedule.idle);
    }
    interrupt_unlock();
}
