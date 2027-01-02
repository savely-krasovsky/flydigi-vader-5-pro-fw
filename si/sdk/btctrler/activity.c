#include "btctrler/activity.h"
#include "btctrler/activity_slots.h"
#include "btctrler/activity_state.h"
#include "btctrler/radio_idle.h"
#include "btctrler/slots.h"
#include "kernel/interrupt.h"

ListHead radio_activities = {&radio_activities, &radio_activities};

static uint8_t activity_timer = UINT8_MAX;
static RadioActivity *current_activity;

/* The queue is empty, or everything in it is paused. */
enum { IDLE_POLL_SLOTS = 8 };

static bool activate(RadioActivity *next)
{
    if (current_activity == next)
        return true;
    if (current_activity) {
        unsigned delay = current_activity->ops->stop(current_activity);
        if (delay) {
            slot_timer_reset(activity_timer, delay);
            return false;
        }
    }
    if (next)
        next->ops->start(next);
    current_activity = next;
    return true;
}

static void append_activity(ListHead *entry)
{
    ListHead *head = &radio_activities;
    ListHead *tail = head->previous;
    head->previous = entry;
    *entry = (ListHead){head, tail};
    tail->next = entry;
}

/* The activity with the greatest credit that has turns left in this round. The
 * order of the queue decides between equals. */
static RadioActivity *next_activity(void)
{
    RadioActivity *next = NULL;
    for (ListHead *entry = radio_activities.next; entry != &radio_activities; entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        if (!(item->state & ACTIVITY_PAUSED) && item->runs < item->quota &&
            (!next || next->credit < item->credit))
            next = item;
    }
    return next;
}

/* Returns whether anything can run in the new round. */
static bool start_round(void)
{
    bool ready = false;
    for (ListHead *entry = radio_activities.next; entry != &radio_activities; entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        item->runs = 0;
        item->credit = item->priority;
        if (!(item->state & ACTIVITY_PAUSED))
            ready = true;
    }
    return ready;
}

/* The one that runs pays with credit. Those that wait earn it up to their priority. */
static void run_activity(RadioActivity *next)
{
    if (!activate(next))
        return;
    list_unlink(&next->entry);
    --next->credit;
    ++next->runs;
    for (ListHead *entry = radio_activities.next; entry != &radio_activities; entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        if (item->credit < item->priority)
            ++item->credit;
    }
    append_activity(&next->entry);
    slot_timer_set(activity_timer, activity_schedule, NULL, next->slots);
}

/* The slot timer calls this without an activity to pick the next one. Forcing
 * the activity that has the radio only renews its window. */
void activity_schedule(void *forced)
{
    RadioActivity *next = forced;
    if (next && current_activity == next) {
        slot_timer_set(activity_timer, activity_schedule, NULL, next->slots);
        return;
    }
    while (!next) {
        next = next_activity();
        if (!next && !start_round()) {
            activate(NULL);
            slot_timer_reset(activity_timer, IDLE_POLL_SLOTS);
            return;
        }
    }
    run_activity(next);
}

void activity_dequeue(RadioActivity *activity)
{
    local_irq_disable();
    list_unlink(&activity->entry);
    if (activity_is_link(activity)) {
        for (ListHead *entry = radio_activities.next; entry != &radio_activities;
             entry = entry->next) {
            RadioActivity *item = ACTIVITY_OWNER(entry);
            if (activity_is_link(item)) {
                activity_adjust(item);
                break;
            }
        }
    }
    if (activity == current_activity) {
        activity->ops->stop(activity);
        current_activity = NULL;
        if (radio_activities.next == &radio_activities) {
            slot_timer_release(activity_timer);
            activity_timer = UINT8_MAX;
        } else {
            activity_schedule(NULL);
        }
    }
    local_irq_enable();
}

static bool is_queued(const RadioActivity *activity)
{
    for (const ListHead *entry = radio_activities.next; entry != &radio_activities;
         entry = entry->next) {
        if (entry == &activity->entry)
            return true;
    }
    return false;
}

void activity_enqueue(RadioActivity *activity)
{
    local_irq_disable();
    if (!is_queued(activity)) {
        activity->runs = 0;
        activity->credit = activity->priority;
        activity->state &= ~ACTIVITY_PAUSED;
        activity_adjust(activity);
        append_activity(&activity->entry);
        if (activity_timer == UINT8_MAX) {
            activity_timer = slot_timer_allocate();
            activity_schedule(NULL);
        } else if (activity_is_link(activity)) {
            activity_schedule(activity);
        }
    }
    local_irq_enable();
}

void activity_add(RadioActivity *activity)
{
    local_irq_disable();
    activity_enqueue(activity);
    local_irq_enable();
}

void activity_remove(RadioActivity *activity)
{
    local_irq_disable();
    activity_dequeue(activity);
    local_irq_enable();
}

void activity_enable(RadioActivity *activity, bool enable)
{
    local_irq_disable();
    if (enable)
        activity->state &= ~ACTIVITY_PAUSED;
    else
        activity->state |= ACTIVITY_PAUSED;
    local_irq_enable();
}

void activity_run(RadioActivity *activity)
{
    local_irq_disable();
    activity_schedule(activity);
    local_irq_enable();
}

void activity_run_for(RadioActivity *activity, unsigned slots)
{
    local_irq_disable();
    activity_schedule(activity);
    slot_timer_reset(activity_timer, slots);
    local_irq_enable();
}

void activity_restart(void)
{
    local_irq_disable();
    for (ListHead *entry = radio_activities.next; entry != &radio_activities; entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        item->runs = 0;
        item->credit = item->priority;
    }
    activate(NULL);
    local_irq_enable();
}

void activity_close_all(void)
{
    local_irq_disable();
    radio_idle_disable();
    RadioActivity *item, *next;
    for (item = ACTIVITY_OWNER(radio_activities.next); &item->entry != &radio_activities;
         item = next) {
        next = ACTIVITY_OWNER(item->entry.next);
        list_unlink(&item->entry);
        if (current_activity == item) {
            item->ops->stop(item);
            current_activity = NULL;
        }
    }
    if (activity_timer != UINT8_MAX) {
        slot_timer_release(activity_timer);
        activity_timer = UINT8_MAX;
    }
    local_irq_enable();
}

void activity_run_others(RadioActivity *current, unsigned slots)
{
    local_irq_disable();
    for (ListHead *item = radio_activities.next; item != &radio_activities; item = item->next) {
        RadioActivity *other = ACTIVITY_OWNER(item);
        if (other->kind == RADIO_CONNECTION && other != current) {
            activity_schedule(other);
            slot_timer_reset(activity_timer, slots);
        }
    }
    local_irq_enable();
}
