#include "sdk/btctrler/activity_slots.h"
#include "sdk/btctrler/activity_state.h"
#include "sdk/btctrler/bulk.h"

/* The length of a turn, in slots. */
enum {
    SHARED_SLOTS = 48,
    TWS_PEER_SLOTS = 64,
    FIRST_LINK_SLOTS = 72,
    PAGE_SLOTS = 128,
    LINK_SLOTS = 128,
    TWS_SLOTS = 350
};

/* What takes turns on the radio already. A TWS scan counts as a link. A TWS
 * page counts as a search but still changes the slot budget of the link. */
typedef struct {
    RadioActivity *links[BR_EDR_LINKS];
    int count, searches;
    bool tws;
} Competition;

static void count_activities(Competition *others)
{
    for (ListHead *entry = radio_activities.next; entry != &radio_activities; entry = entry->next) {
        RadioActivity *item = ACTIVITY_OWNER(entry);
        switch (item->kind) {
            case RADIO_CONNECTION:
                others->links[others->count++] = item;
                break;
            case RADIO_TWS_SCAN:
                others->links[others->count++] = item;
                others->tws = true;
                break;
            case RADIO_IDLE:
                break;
            case RADIO_TWS_PAGE:
                others->tws = true;
                ++others->searches;
                break;
            default:
                ++others->searches;
                break;
        }
    }
}

static void set_search_slots(RadioActivity *search)
{
    switch (search->kind) {
        case RADIO_PAGE:
            search->slots = PAGE_SLOTS;
            break;
        case RADIO_IDLE:
            break;
        case RADIO_INQUIRY_SCAN:
            search->slots = INQUIRY_SCAN_SLOTS;
            break;
        default:
            search->slots = DISCOVERY_SLOTS;
            break;
    }
}

/* The link that is already in the queue changes its audio profile. */
static void adjust_active_link(RadioActivity *link, unsigned audio_slots)
{
    if (link->profile == PROFILE_SBC)
        link->default_slots = link->slots = audio_slots;
    else if (link->profile == PROFILE_IDLE && link->default_slots)
        link->slots = link->default_slots;
}

static void adjust_tws(RadioActivity *activity, RadioActivity *link, int searches)
{
    if (activity_is_link(activity)) {
        if (activity == link) {
            adjust_active_link(activity, TWS_SLOTS);
            return;
        }
        RadioActivity *scan = link, *connection = activity;
        if (activity->kind == RADIO_TWS_SCAN) {
            scan = activity;
            connection = link;
        }
        scan->default_slots = scan->slots = DISCOVERY_SLOTS;
        link->quota = 1;
        connection->default_slots = connection->slots = TWS_PEER_SLOTS;
        return;
    }

    set_search_slots(activity);
    link->quota = searches + 1;
    if (activity->kind != RADIO_PAGE) {
        link->default_slots = link->slots = TWS_SLOTS;
    } else if (link->profile == PROFILE_SBC) {
        link->default_slots = TWS_SLOTS;
        link->slots = LINK_SLOTS;
    } else {
        link->slots = link->default_slots = DISCOVERY_SLOTS;
    }
}

static void add_second_link(RadioActivity *activity, RadioActivity *link)
{
    if (link->profile == PROFILE_SBC) {
        link->default_slots = SHARED_SLOTS;
        link->slots = LINK_SLOTS;
    } else {
        link->quota = 1;
        link->slots = SHARED_SLOTS;
    }
    activity->slots = SHARED_SLOTS;
}

static void adjust_one_link(RadioActivity *activity, RadioActivity *link, int searches)
{
    if (activity == link) {
        adjust_active_link(activity, LINK_SLOTS);
        return;
    }
    if (activity->kind == RADIO_CONNECTION) {
        add_second_link(activity, link);
        return;
    }

    set_search_slots(activity);
    if (activity->kind == RADIO_PAGE)
        link->slots = link->profile == PROFILE_SBC ? LINK_SLOTS : SHARED_SLOTS;
    else if (activity->kind != RADIO_IDLE && activity->kind != RADIO_INQUIRY_SCAN)
        link->slots = LINK_SLOTS;
    link->quota = searches + 1;
}

static void adjust_two_links(RadioActivity *activity)
{
    if (activity->profile == PROFILE_SBC) {
        activity->slots = LINK_SLOTS;
        activity->default_slots = SHARED_SLOTS;
    } else if (activity->profile == PROFILE_IDLE && activity->default_slots) {
        activity->slots = activity->default_slots;
    }
}

void activity_adjust(RadioActivity *activity)
{
    Competition others = {.tws =
                              activity->kind == RADIO_TWS_SCAN || activity->kind == RADIO_TWS_PAGE};
    count_activities(&others);

    if (!others.count) {
        if (activity_is_link(activity))
            activity->slots = FIRST_LINK_SLOTS;
        else
            set_search_slots(activity);
    } else if (others.tws) {
        if (others.count == 1)
            adjust_tws(activity, others.links[0], others.searches);
    } else if (others.count == 1) {
        adjust_one_link(activity, others.links[0], others.searches);
    } else if (others.count == BR_EDR_LINKS) {
        adjust_two_links(activity);
    }
}
