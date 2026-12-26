#include "bluetooth/activity.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/radio_idle.h"

static RadioActivity *current_activity;

enum { PAUSED = 2, PROFILE_IDLE = 1, PROFILE_SBC = 2 };

static void detach_activity(ListHead *entry)
{
    list_unlink(entry);
}

static bool is_link(const RadioActivity *activity)
{
    return activity->kind == RADIO_CONNECTION || activity->kind == RADIO_TWS_SCAN;
}

static void restore_slots(RadioActivity *activity, unsigned slots, unsigned default_slots)
{
    if (activity->profile == PROFILE_IDLE) {
        if (activity->default_slots)
            activity->slots = activity->default_slots;
    } else if (activity->profile == PROFILE_SBC) {
        activity->slots = slots;
        activity->default_slots = default_slots;
    }
}

/* Inquiry and paging windows share the scheduler with up to two links.
 * The search count determines how many turns a link gets in each round. */
void activity_adjust(RadioActivity *activity)
{
    RadioActivity *link = NULL;
    unsigned links = 0, searches = 0;
    bool tws = activity->kind == RADIO_TWS_PAGE || activity->kind == RADIO_TWS_SCAN;
    for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
         entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        if (item->kind == RADIO_TWS_PAGE || item->kind == RADIO_TWS_SCAN)
            tws = true;
        if (is_link(item)) {
            link = item;
            ++links;
        } else if (item->kind != RADIO_IDLE) {
            ++searches;
        }
    }

    unsigned window = activity->kind == RADIO_INQUIRY_SCAN ? 26
                      : activity->kind == RADIO_PAGE       ? 128
                                                           : 32;
    if (!links) {
        if (activity->kind != RADIO_IDLE)
            activity->slots = is_link(activity) ? 72 : window;
        return;
    }
    if (links > 1) {
        if (!tws && links == 2)
            restore_slots(activity, 128, 48);
        return;
    }

    if (is_link(activity)) {
        if (activity == link) {
            unsigned slots = tws ? 350 : 128;
            restore_slots(activity, slots, slots);
        } else if (tws) {
            RadioActivity *scan = activity->kind == RADIO_TWS_SCAN ? activity : link;
            RadioActivity *connection = scan == activity ? link : activity;
            scan->slots = scan->default_slots = 32;
            link->quota = 1;
            connection->slots = connection->default_slots = 64;
        } else {
            if (link->profile == PROFILE_SBC) {
                link->default_slots = 48;
                link->slots = 128;
            } else {
                link->quota = 1;
                link->slots = 48;
            }
            activity->slots = 48;
        }
        return;
    }

    link->quota = searches + 1;
    if (activity->kind != RADIO_IDLE)
        activity->slots = window;
    if (tws) {
        if (activity->kind == RADIO_PAGE) {
            link->default_slots = link->profile == PROFILE_SBC ? 350 : 32;
            link->slots = link->profile == PROFILE_SBC ? 128 : 32;
        } else {
            link->default_slots = link->slots = 350;
        }
    } else if (activity->kind == RADIO_PAGE) {
        link->slots = link->profile == PROFILE_SBC ? 128 : 48;
    } else if (activity->kind != RADIO_IDLE && activity->kind != RADIO_INQUIRY_SCAN) {
        link->slots = 128;
    }
}

/* The SDK keeps activity dispatch, queue management and idle removal
 * in the controller's link_task_code section. */
#define LINK_TASK_CODE __attribute__((section(".text.link_task_code")))
static LINK_TASK_CODE uint8_t activate(RadioActivity *next)
{
    if (current_activity == next)
        return true;
    if (current_activity) {
        unsigned delay = current_activity->ops->stop(current_activity);
        if (delay) {
            slot_timer_reset(runtime.activity_timer, delay);
            return false;
        }
    }
    if (next)
        next->ops->start(next);
    current_activity = next;
    return true;
}

static LINK_TASK_CODE void append_activity(ListHead *entry)
{
    ListHead *head = &runtime.activities;
    ListHead *tail = head->previous;
    head->previous = entry;
    *entry = (ListHead){head, tail};
    tail->next = entry;
}

/* On a timer tick, prefer the greatest credit and break ties in queue
 * order. Forcing the current owner only renews its window. A fresh round
 * begins once every unpaused activity has spent its quota. */
LINK_TASK_CODE void activity_schedule(void *forced)
{
    RadioActivity *next = forced;
    RadioActivity *item;
retry:
    if (!next) {
        for (item = ACTIVITY_OWNER(runtime.activities.next); &item->entry != &runtime.activities;
             item = ACTIVITY_OWNER(item->entry.next)) {
            if (!(item->state & PAUSED) && item->runs < item->quota &&
                (!next || next->credit < item->credit))
                next = item;
        }
    } else if (current_activity == next) {
        slot_timer_set(runtime.activity_timer, activity_schedule, NULL, next->slots);
        return;
    }
    if (next) {
        if (activate(next) != true)
            return;
        detach_activity(&next->entry);
        --next->credit;
        ++next->runs;
        for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
             entry = entry->next) {
            item = ACTIVITY_OWNER(entry);
            if (item->credit < item->priority)
                ++item->credit;
        }
        append_activity(&next->entry);
        slot_timer_set(runtime.activity_timer, activity_schedule, NULL, next->slots);
    } else {
        uint8_t ready = 0;
        for (item = ACTIVITY_OWNER(runtime.activities.next); &item->entry != &runtime.activities;
             item = ACTIVITY_OWNER(item->entry.next)) {
            item->runs = 0;
            item->credit = item->priority;
            if (!(item->state & PAUSED))
                ready = 1;
        }
        if (ready)
            goto retry;
        activate(NULL);
        slot_timer_reset(runtime.activity_timer, 8);
    }
}

LINK_TASK_CODE void activity_dequeue(RadioActivity *activity)
{
    interrupt_lock();
    detach_activity(&activity->entry);
    if (activity->kind == RADIO_CONNECTION || activity->kind == RADIO_TWS_SCAN) {
        for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
             entry = entry->next) {
            RadioActivity *item = ACTIVITY_OWNER(entry);
            if (item->kind == RADIO_CONNECTION || item->kind == RADIO_TWS_SCAN) {
                activity_adjust(item);
                break;
            }
        }
    }
    if (activity == current_activity) {
        activity->ops->stop(activity);
        ListHead *head = &runtime.activities;
        current_activity = NULL;
        if (head->next == head) {
            slot_timer_release(runtime.activity_timer);
            runtime.activity_timer = UINT8_MAX;
        } else {
            activity_schedule(NULL);
        }
    }
    interrupt_unlock();
}

LINK_TASK_CODE void radio_idle_disable(void)
{
    interrupt_lock();
    if (controller.radio_idle_active & 1) {
        controller.radio_idle_active = 0;
        controller.radio_idle_until = 0;
        activity_dequeue(&controller.radio_idle);
    }
    interrupt_unlock();
}

LINK_TASK_CODE void activity_enqueue(RadioActivity *activity)
{
    interrupt_lock();
    for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
         entry = entry->next) {
        if (ACTIVITY_OWNER(entry) == activity)
            goto done;
    }
    activity->runs = 0;
    activity->credit = activity->priority;
    activity->state &= ~PAUSED;
    activity_adjust(activity);
    append_activity(&activity->entry);
    if (runtime.activity_timer == UINT8_MAX) {
        runtime.activity_timer = slot_timer_allocate();
        activity_schedule(NULL);
    } else if (activity->kind == RADIO_CONNECTION || activity->kind == RADIO_TWS_SCAN) {
        activity_schedule(activity);
    }
done:
    interrupt_unlock();
}

LINK_TASK_CODE void activity_add(RadioActivity *activity)
{
    interrupt_lock();
    activity_enqueue(activity);
    interrupt_unlock();
}

void activity_remove(RadioActivity *activity)
{
    interrupt_lock();
    activity_dequeue(activity);
    interrupt_unlock();
}

void activity_enable(RadioActivity *activity, bool enable)
{
    interrupt_lock();
    if (enable)
        activity->state &= ~PAUSED;
    else
        activity->state |= PAUSED;
    interrupt_unlock();
}

void activity_run(RadioActivity *activity)
{
    interrupt_lock();
    activity_schedule(activity);
    interrupt_unlock();
}

void activity_run_for(RadioActivity *activity, unsigned slots)
{
    interrupt_lock();
    activity_schedule(activity);
    slot_timer_reset(runtime.activity_timer, slots);
    interrupt_unlock();
}

void activity_restart(void)
{
    interrupt_lock();
    for (ListHead *entry = runtime.activities.next; entry != &runtime.activities;
         entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        item->runs = 0;
        item->credit = item->priority;
    }
    activate(NULL);
    interrupt_unlock();
}

void activity_close_all(void)
{
    interrupt_lock();
    radio_idle_disable();
    ListHead *entry = runtime.activities.next;
    while (entry != &runtime.activities) {
        ListHead *next = entry->next;
        RadioActivity *item = ACTIVITY_OWNER(entry);
        detach_activity(entry);
        if (current_activity == item) {
            item->ops->stop(item);
            current_activity = NULL;
        }
        entry = next;
    }
    if (runtime.activity_timer != UINT8_MAX) {
        slot_timer_release(runtime.activity_timer);
        runtime.activity_timer = UINT8_MAX;
    }
    interrupt_unlock();
}

void activity_run_others(RadioActivity *current, unsigned slots)
{
    interrupt_lock();
    for (ListHead *item = runtime.activities.next; item != &runtime.activities; item = item->next) {
        RadioActivity *other = ACTIVITY_OWNER(item);
        if (other->kind == RADIO_CONNECTION && other != current) {
            activity_schedule(other);
            slot_timer_reset(runtime.activity_timer, slots);
        }
    }
    interrupt_unlock();
}
