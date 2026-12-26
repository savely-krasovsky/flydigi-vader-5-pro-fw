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
    RADIO_TWS_CONNECTION = 256,
    RADIO_TWS_SEARCH = 512,
};

struct RadioActivity {
    uint8_t profile, state;
    uint8_t runs, quota, priority, credit;
    uint16_t kind, slots, default_slots;
    uint32_t interval;
    ListHead entry;
    const ActivityOps *ops;
};

_Static_assert(sizeof(RadioActivity) == 28 && offsetof(RadioActivity, entry) == 16 &&
                   offsetof(RadioActivity, ops) == 24,
               "Classic radio activity");

static inline RadioActivity *activity_owner(ListHead *entry)
{
    return (RadioActivity *)((uint8_t *)entry - offsetof(RadioActivity, entry));
}

extern ListHead activities;
extern uint8_t activity_timer;

void activity_adjust(RadioActivity *activity);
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
