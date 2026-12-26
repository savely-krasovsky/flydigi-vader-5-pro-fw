#include "bluetooth/radio_idle.h"
#include "bluetooth/activity.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/slot_timer.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"

enum { IDLE_WINDOW = 336, IDLE_DELAY = 8, IDLE_SLEEP = 322, SNIFF = 2 };
static uint8_t idle_timer = UINT8_MAX;

void radio_idle_set_deadline(uint32_t clock)
{
    interrupt_lock();
    controller.radio_idle_until = clock;
    interrupt_unlock();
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
    if (controller.radio_idle_active)
        classic_request_sleep((uintptr_t)duration);
}

static unsigned idle_start(RadioActivity *activity)
{
    uint32_t end = controller.radio_idle_until;
    if (end) {
        int32_t remaining = end - classic_clock();
        if (remaining > 64) {
            if (idle_timer == UINT8_MAX)
                idle_timer = slot_timer_allocate();
            slot_timer_set(idle_timer, idle_timeout, (void *)(uintptr_t)(remaining - 8),
                           IDLE_DELAY);
        }
        activity->slots = remaining + 32;
    } else {
        activity->slots = IDLE_WINDOW;
        if (idle_timer == UINT8_MAX)
            idle_timer = slot_timer_allocate();
        slot_timer_set(idle_timer, idle_timeout, (void *)IDLE_SLEEP, IDLE_DELAY);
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

void radio_idle_disable(void)
{
    interrupt_lock();
    if (controller.radio_idle_active & 1) {
        controller.radio_idle_active = 0;
        controller.radio_idle_until = 0;
        activity_dequeue(&controller.radio_idle);
    }
    interrupt_unlock();
}

void radio_idle_enable(void)
{
    interrupt_lock();
    ListHead *links = &baseband.links;
    for (ListHead *entry = links->next; entry != links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (link->frame && !(link->mode_flags & SNIFF))
            goto done;
    }

    uint16_t busy = 0;
    for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
         entry = entry->next) {
        RadioActivity *item = activity_owner(entry);
        busy |= item->kind;
    }
    interrupt_unlock();
    if (busy & (RADIO_PAGE | RADIO_INQUIRY | 0xff00))
        return;

    /* Paging may have started between the two critical sections. */
    interrupt_lock();
    for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
         entry = entry->next) {
        RadioActivity *item = activity_owner(entry);
        if (item->kind & RADIO_PAGE)
            goto done;
    }
    if (!controller.radio_idle_active) {
        controller.radio_idle_active = 1;
        controller.radio_idle.kind = RADIO_IDLE;
        controller.radio_idle.slots = IDLE_WINDOW;
        controller.radio_idle.quota = 1;
        controller.radio_idle.priority = 0;
        controller.radio_idle.ops = &idle_ops;
        controller.radio_idle.profile = 1;
        activity_enqueue(&controller.radio_idle);
    }
done:
    interrupt_unlock();
}
