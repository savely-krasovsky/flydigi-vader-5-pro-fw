#include "bluetooth/activity.h"
#include "bluetooth/bulk.h"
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

/* Inquiry and paging windows share the scheduler with up to two links.
 * The search count determines how many turns a link gets in each round. */
void activity_adjust(RadioActivity *activity)
{
    enum {
        INQUIRY_SCAN_SLOTS = 26,
        SCAN_SLOTS = 32,
        SHARED_SLOTS = 48,
        TWS_PEER_SLOTS = 64,
        FIRST_LINK_SLOTS = 72,
        PAGE_SLOTS = 128,
        LINK_SLOTS = 128,
        TWS_SLOTS = 350
    };
    RadioActivity *links[BR_EDR_LINKS];
    ListHead *entry;
    int searches = 0, count = 0, tws = 0;

    for (entry = runtime.activities.next; entry != &runtime.activities; entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        switch (item->kind) {
            case RADIO_CONNECTION:
                links[count++] = item;
                break;
            case RADIO_TWS_SCAN:
                links[count++] = item;
                ++tws;
                break;
            case RADIO_IDLE:
                break;
            case RADIO_TWS_PAGE:
                ++tws;
                /* fall through */
            default:
                ++searches;
                break;
        }
    }
    if (activity->kind == RADIO_TWS_SCAN || activity->kind == RADIO_TWS_PAGE)
        ++tws;

    if (!count) {
        switch (activity->kind) {
            case RADIO_CONNECTION:
            case RADIO_TWS_SCAN:
                activity->slots = FIRST_LINK_SLOTS;
                break;
            case RADIO_PAGE:
                activity->slots = PAGE_SLOTS;
                break;
            case RADIO_IDLE:
                break;
            default:
                if (activity->kind == RADIO_INQUIRY_SCAN)
                    activity->slots = INQUIRY_SCAN_SLOTS;
                else
                    activity->slots = SCAN_SLOTS;
                break;
        }
        return;
    }

    /* TWS page scans count as links. A TWS page counts as a search
     * but still changes the slot budget of the active link. */
    if (tws) {
        if (count != 1)
            return;
        switch (activity->kind) {
            case RADIO_CONNECTION:
            case RADIO_TWS_SCAN:
                if (activity == links[0]) {
                    if (activity->profile == PROFILE_SBC) {
                        activity->default_slots = activity->slots = TWS_SLOTS;
                    } else if (activity->profile == PROFILE_IDLE && activity->default_slots) {
                        activity->slots = activity->default_slots;
                    }
                } else {
                    RadioActivity *scan = links[0], *connection = activity;
                    if (activity->kind == RADIO_TWS_SCAN) {
                        scan = activity;
                        connection = links[0];
                    }
                    scan->default_slots = scan->slots = SCAN_SLOTS;
                    links[0]->quota = 1;
                    connection->default_slots = connection->slots = TWS_PEER_SLOTS;
                }
                return;
            case RADIO_PAGE:
                activity->slots = PAGE_SLOTS;
                break;
            case RADIO_IDLE:
                break;
            default:
                if (activity->kind == RADIO_INQUIRY_SCAN)
                    activity->slots = INQUIRY_SCAN_SLOTS;
                else
                    activity->slots = SCAN_SLOTS;
                break;
        }
        links[0]->quota = searches + 1;
        if (activity->kind == RADIO_PAGE) {
            if (links[0]->profile == PROFILE_SBC) {
                links[0]->default_slots = TWS_SLOTS;
                links[0]->slots = LINK_SLOTS;
            } else {
                links[0]->slots = links[0]->default_slots = SCAN_SLOTS;
            }
        } else {
            links[0]->default_slots = links[0]->slots = TWS_SLOTS;
        }
        return;
    }

    /* With one regular link, adding a peer and restoring the active
     * link have different effects on its next turn. */
    if (count == 1) {
        switch (activity->kind) {
            case RADIO_CONNECTION:
                if (activity == links[0]) {
                    if (activity->profile == PROFILE_SBC) {
                        activity->default_slots = activity->slots = LINK_SLOTS;
                    } else if (activity->profile == PROFILE_IDLE && activity->default_slots) {
                        activity->slots = activity->default_slots;
                    }
                } else {
                    if (links[0]->profile == PROFILE_SBC) {
                        links[0]->default_slots = SHARED_SLOTS;
                        links[0]->slots = LINK_SLOTS;
                    } else {
                        links[0]->quota = 1;
                        links[0]->slots = SHARED_SLOTS;
                    }
                    activity->slots = SHARED_SLOTS;
                }
                return;
            case RADIO_PAGE:
                activity->slots = PAGE_SLOTS;
                if (links[0]->profile == PROFILE_SBC)
                    links[0]->slots = LINK_SLOTS;
                else
                    links[0]->slots = SHARED_SLOTS;
                break;
            case RADIO_IDLE:
                break;
            case RADIO_INQUIRY_SCAN:
                activity->slots = INQUIRY_SCAN_SLOTS;
                break;
            default:
                links[0]->slots = LINK_SLOTS;
                /* fall through */
            case RADIO_TWS_PAGE:
                activity->slots = SCAN_SLOTS;
                break;
        }
        links[0]->quota = searches + 1;
    } else if (count == BR_EDR_LINKS) {
        if (activity->profile == PROFILE_SBC) {
            activity->slots = LINK_SLOTS;
            activity->default_slots = SHARED_SLOTS;
        } else if (activity->profile == PROFILE_IDLE && activity->default_slots) {
            activity->slots = activity->default_slots;
        }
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
    RadioActivity *item, *next;
    for (item = ACTIVITY_OWNER(runtime.activities.next); &item->entry != &runtime.activities;
         item = next) {
        next = ACTIVITY_OWNER(item->entry.next);
        detach_activity(&item->entry);
        if (current_activity == item) {
            item->ops->stop(item);
            current_activity = NULL;
        }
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
