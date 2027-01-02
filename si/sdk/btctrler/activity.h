#ifndef SI_ACTIVITY_H
#define SI_ACTIVITY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "base/list.h"

typedef struct RadioActivity RadioActivity;
typedef struct {
    unsigned (*start)(RadioActivity *activity);
    unsigned (*stop)(RadioActivity *activity);
} ActivityOps;

enum {
    RADIO_IDLE = 1,
    RADIO_INQUIRY_SCAN = 2,
    RADIO_PAGE_SCAN = 4,
    RADIO_INQUIRY = 8,
    RADIO_PAGE = 16,
    RADIO_CONNECTION = 32,
    RADIO_TWS_PAGE = 64,
    RADIO_TWS_SCAN = 128,
    RADIO_TWS_SEARCH = 512,
};

/* What a link carries. Everything else is idle. */
enum { PROFILE_IDLE = 1, PROFILE_SBC = 2 };

/* Flags in RadioActivity.state. */
enum { ACTIVITY_PAUSED = 2 };

/* The length of a turn, in slots. */
enum { INQUIRY_SCAN_SLOTS = 26, DISCOVERY_SLOTS = 32 };

/* How far the owner of an activity is. It keeps this in its own state field. */
enum TurnState {
    TURN_PENDING = 1,
    TURN_ACTIVE = 2,
    TURN_PAUSED = 3,
    TURN_DONE = 4,
};

struct RadioActivity {
    uint8_t profile, state;
    uint8_t runs, quota, priority, credit;
    uint16_t kind, slots, default_slots;
    uint32_t interval;
    ListHead entry;
    const ActivityOps *ops;
};

_Static_assert(sizeof(ActivityOps) == 8 && offsetof(ActivityOps, stop) == 4,
               "Activity callback table");
_Static_assert(sizeof(RadioActivity) == 28 && offsetof(RadioActivity, runs) == 2 &&
                   offsetof(RadioActivity, credit) == 5 && offsetof(RadioActivity, kind) == 6 &&
                   offsetof(RadioActivity, slots) == 8 &&
                   offsetof(RadioActivity, default_slots) == 10 &&
                   offsetof(RadioActivity, interval) == 12 &&
                   offsetof(RadioActivity, entry) == 16 && offsetof(RadioActivity, ops) == 24,
               "Classic radio activity");

#define ACTIVITY_OWNER(node) ((RadioActivity *)((uint8_t *)(node) - offsetof(RadioActivity, entry)))

static inline bool activity_is_link(const RadioActivity *activity)
{
    return activity->kind == RADIO_CONNECTION || activity->kind == RADIO_TWS_SCAN;
}

/* Every activity but the idle one runs once in a round. */
static inline void activity_init(RadioActivity *activity, unsigned kind, unsigned slots,
                                 unsigned priority, const ActivityOps *ops)
{
    activity->kind = kind;
    activity->slots = slots;
    activity->quota = 1;
    activity->priority = priority;
    activity->ops = ops;
    activity->profile = PROFILE_IDLE;
}

void activity_schedule(void *forced);
void activity_enqueue(RadioActivity *activity);
void activity_dequeue(RadioActivity *activity);
void activity_add(RadioActivity *activity);
void activity_remove(RadioActivity *activity);
void activity_enable(RadioActivity *activity, bool enable);
void activity_run(RadioActivity *activity);
void activity_run_for(RadioActivity *activity, unsigned slots);
void activity_run_others(RadioActivity *current, unsigned slots);
void activity_close_all(void);
void activity_restart(void);

#endif
